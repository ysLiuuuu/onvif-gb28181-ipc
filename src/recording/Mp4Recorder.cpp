#include "Mp4Recorder.hpp"
#include <algorithm>
#include <chrono>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <map>
#include <sstream>
extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/error.h>
#include <libavutil/mem.h>
}
#include <spdlog/spdlog.h>

namespace {
std::string trim(std::string s) {
    auto ws = [](unsigned char c) { return std::isspace(c); };
    s.erase(s.begin(), std::find_if_not(s.begin(), s.end(), ws));
    s.erase(std::find_if_not(s.rbegin(), s.rend(), ws).base(), s.end());
    return s;
}
std::string lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return std::tolower(c); });
    return s;
}
std::string fferr(int code) {
    char b[AV_ERROR_MAX_STRING_SIZE]{};
    return av_make_error_string(b, sizeof(b), code);
}
struct Nal {
    const uint8_t* data;
    size_t size;
    uint8_t type;
};
std::vector<Nal> nals(const uint8_t* data, size_t size) {
    std::vector<Nal> out;
    auto sc = [&](size_t p) {
        if (p + 3 <= size && data[p] == 0 && data[p + 1] == 0 && data[p + 2] == 1)
            return size_t(3);
        if (p + 4 <= size && data[p] == 0 && data[p + 1] == 0 && data[p + 2] == 0 &&
            data[p + 3] == 1)
            return size_t(4);
        return size_t(0);
    };
    size_t p = 0;
    while (p < size) {
        size_t prefix = 0;
        while (p < size && !(prefix = sc(p)))
            ++p;
        if (!prefix)
            break;
        size_t begin = p + prefix, next = begin;
        while (next < size && !sc(next))
            ++next;
        if (next > begin)
            out.push_back({data + begin, next - begin, static_cast<uint8_t>(data[begin] & 0x1f)});
        p = next;
    }
    return out;
}
bool key_frame(const uint8_t* data, size_t size) {
    auto list = nals(data, size);
    return std::any_of(list.begin(), list.end(), [](const Nal& n) { return n.type == 5; });
}
} // namespace

Mp4Recorder::~Mp4Recorder() {
    stop();
}

bool Mp4Recorder::load_config(const std::string& path, RecordingConfig& c) {
    std::ifstream f(path);
    if (!f)
        return false;
    std::map<std::string, std::string> v;
    std::string line;
    while (std::getline(f, line)) {
        line = trim(line);
        if (line.empty() || line[0] == '#' || line[0] == ';' || line[0] == '[')
            continue;
        auto p = line.find('=');
        if (p != std::string::npos)
            v[lower(trim(line.substr(0, p)))] = trim(line.substr(p + 1));
    }
    if (v.count("enabled")) {
        auto x = lower(v["enabled"]);
        c.enabled = x == "1" || x == "true" || x == "yes";
    }
    if (v.count("output_dir"))
        c.output_dir = v["output_dir"];
    if (v.count("segment_duration_seconds"))
        c.segment_duration_seconds = std::stoul(v["segment_duration_seconds"]);
    if (v.count("segment_size_mb"))
        c.segment_size_mb = std::stoul(v["segment_size_mb"]);
    if (v.count("max_queue_frames"))
        c.max_queue_frames = std::stoul(v["max_queue_frames"]);
    return true;
}

bool Mp4Recorder::start(const RecordingConfig& c, int w, int h, int fps) {
    if (running_ || !c.enabled)
        return true;
    if (c.output_dir.empty() || w <= 0 || h <= 0 || fps <= 0 || c.max_queue_frames == 0)
        return false;
    std::error_code ec;
    std::filesystem::create_directories(c.output_dir, ec);
    if (ec) {
        spdlog::error("[recording] create {} failed: {}", c.output_dir, ec.message());
        return false;
    }
    config_ = c;
    width_ = w;
    height_ = h;
    fps_ = fps;
    running_ = true;
    thread_ = std::thread(&Mp4Recorder::worker, this);
    spdlog::info("[recording] enabled dir={} duration={}s size={}MB", c.output_dir,
                 c.segment_duration_seconds, c.segment_size_mb);
    return true;
}
void Mp4Recorder::push_h264(const uint8_t* data, size_t size, uint64_t pts) {
    if (!running_ || !data || !size)
        return;
    Frame frame{{data, data + size}, pts, key_frame(data, size)};
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (queue_.size() >= config_.max_queue_frames) {
            if (++dropped_ == 1 || dropped_ % 100 == 0)
                spdlog::warn("[recording] queue full, dropped {} frames", dropped_);
            return;
        }
        queue_.push_back(std::move(frame));
    }
    condition_.notify_one();
}
void Mp4Recorder::stop() {
    if (!running_.exchange(false))
        return;
    condition_.notify_all();
    if (thread_.joinable())
        thread_.join();
}
void Mp4Recorder::update_parameter_sets(const Frame& f) {
    for (auto& n : nals(f.data.data(), f.data.size())) {
        if (n.type == 7)
            sps_.assign(n.data, n.data + n.size);
        else if (n.type == 8)
            pps_.assign(n.data, n.data + n.size);
    }
}

bool Mp4Recorder::open_segment(uint64_t pts) {
    if (sps_.empty() || pps_.empty())
        return false;
    auto now = std::chrono::system_clock::now();
    auto t = std::chrono::system_clock::to_time_t(now);
    std::tm tm{};
    localtime_r(&t, &tm);
    std::ostringstream name;
    name << "record_" << std::put_time(&tm, "%Y%m%d_%H%M%S") << "_" << std::setw(4)
         << std::setfill('0') << sequence_++ << ".mp4";
    final_path_ = (std::filesystem::path(config_.output_dir) / name.str()).string();
    partial_path_ = final_path_ + ".part";
    int r = avformat_alloc_output_context2(&format_, nullptr, "mp4", partial_path_.c_str());
    if (r < 0 || !format_) {
        spdlog::error("[recording] alloc MP4 failed: {}", fferr(r));
        format_ = nullptr;
        return false;
    }
    stream_ = avformat_new_stream(format_, nullptr);
    if (!stream_) {
        close_segment();
        return false;
    }
    stream_->time_base = {1, 1000};
    stream_->avg_frame_rate = {fps_, 1};
    auto* p = stream_->codecpar;
    p->codec_type = AVMEDIA_TYPE_VIDEO;
    p->codec_id = AV_CODEC_ID_H264;
    p->width = width_;
    p->height = height_;
    p->format = AV_PIX_FMT_YUV420P;
    size_t n = 8 + sps_.size() + pps_.size();
    p->extradata = static_cast<uint8_t*>(av_mallocz(n + AV_INPUT_BUFFER_PADDING_SIZE));
    if (!p->extradata) {
        close_segment();
        return false;
    }
    const uint8_t sc[4] = {0, 0, 0, 1};
    std::copy(sc, sc + 4, p->extradata);
    std::copy(sps_.begin(), sps_.end(), p->extradata + 4);
    std::copy(sc, sc + 4, p->extradata + 4 + sps_.size());
    std::copy(pps_.begin(), pps_.end(), p->extradata + 8 + sps_.size());
    p->extradata_size = n;
    r = avio_open(&format_->pb, partial_path_.c_str(), AVIO_FLAG_WRITE);
    if (r >= 0)
        r = avformat_write_header(format_, nullptr);
    if (r < 0) {
        spdlog::error("[recording] open {} failed: {}", partial_path_, fferr(r));
        close_segment();
        return false;
    }
    first_pts_ms_ = pts;
    spdlog::info("[recording] segment started: {}", final_path_);
    return true;
}
bool Mp4Recorder::write_frame(const Frame& f) {
    AVPacket* pkt = av_packet_alloc();
    if (!pkt)
        return false;
    int r = av_new_packet(pkt, f.data.size());
    if (r >= 0) {
        std::copy(f.data.begin(), f.data.end(), pkt->data);
        pkt->stream_index = stream_->index;
        const AVRational milliseconds{1, 1000};
        pkt->pts = pkt->dts =
            av_rescale_q(f.pts_ms - first_pts_ms_, milliseconds, stream_->time_base);
        pkt->duration =
            std::max<int64_t>(1, av_rescale_q(1, AVRational{1, fps_}, stream_->time_base));
        if (f.key)
            pkt->flags |= AV_PKT_FLAG_KEY;
        r = av_interleaved_write_frame(format_, pkt);
    }
    av_packet_free(&pkt);
    if (r < 0)
        spdlog::error("[recording] write failed: {}", fferr(r));
    return r >= 0;
}
bool Mp4Recorder::should_rotate(uint64_t pts) const {
    return (config_.segment_duration_seconds &&
            pts - first_pts_ms_ >= uint64_t(config_.segment_duration_seconds) * 1000) ||
           (config_.segment_size_mb && format_ && format_->pb &&
            avio_tell(format_->pb) >= int64_t(config_.segment_size_mb) * 1024 * 1024);
}
void Mp4Recorder::close_segment() {
    if (!format_)
        return;
    if (format_->pb) {
        int r = av_write_trailer(format_);
        if (r < 0)
            spdlog::error("[recording] trailer failed: {}", fferr(r));
        avio_closep(&format_->pb);
    }
    avformat_free_context(format_);
    format_ = nullptr;
    stream_ = nullptr;
    if (!partial_path_.empty()) {
        std::error_code ec;
        std::filesystem::rename(partial_path_, final_path_, ec);
        if (ec)
            spdlog::error("[recording] finalize failed: {}", ec.message());
        else
            spdlog::info("[recording] segment finalized: {}", final_path_);
    }
    partial_path_.clear();
    final_path_.clear();
}
void Mp4Recorder::worker() {
    while (running_ || !queue_.empty()) {
        Frame f;
        {
            std::unique_lock<std::mutex> lock(mutex_);
            condition_.wait(lock, [&] { return !running_ || !queue_.empty(); });
            if (queue_.empty())
                continue;
            f = std::move(queue_.front());
            queue_.pop_front();
        }
        update_parameter_sets(f);
        if (!format_) {
            if (!f.key || !open_segment(f.pts_ms))
                continue;
        } else if (f.key && should_rotate(f.pts_ms)) {
            close_segment();
            if (!open_segment(f.pts_ms))
                continue;
        }
        write_frame(f);
    }
    close_segment();
    spdlog::info("[recording] stopped, dropped={}", dropped_);
}

extern "C" __attribute__((visibility("default"))) void*
mp4_recorder_create(const RecordingConfig* config, int width, int height, int fps) {
    auto* recorder = new Mp4Recorder();
    if (!recorder->start(*config, width, height, fps)) {
        delete recorder;
        return nullptr;
    }
    return recorder;
}
extern "C" __attribute__((visibility("default"))) void
mp4_recorder_push(void* opaque, const uint8_t* data, size_t size, uint64_t pts_ms) {
    static_cast<Mp4Recorder*>(opaque)->push_h264(data, size, pts_ms);
}
extern "C" __attribute__((visibility("default"))) void mp4_recorder_destroy(void* opaque) {
    delete static_cast<Mp4Recorder*>(opaque);
}
