#include "Mp4Recorder.hpp"
#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <fstream>
#include <map>
#include <spdlog/spdlog.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

namespace {
std::string t(std::string s) {
    auto ws = [](unsigned char c) { return std::isspace(c); };
    s.erase(s.begin(), std::find_if_not(s.begin(), s.end(), ws));
    s.erase(std::find_if_not(s.rbegin(), s.rend(), ws).base(), s.end());
    return s;
}
std::string l(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return std::tolower(c); });
    return s;
}
struct WireHeader {
    uint64_t pts_ms;
    uint32_t size;
    uint32_t reserved;
};
} // namespace

Mp4Recorder::~Mp4Recorder() {
    stop();
}
bool Mp4Recorder::load_config(const std::string& path, RecordingConfig& c) {
    std::ifstream f(path);
    if (!f)
        return false;
    std::string line;
    while (std::getline(f, line)) {
        line = t(line);
        if (line.empty() || line.front() == '#' || line.front() == ';' || line.front() == '[')
            continue;
        const auto p = line.find('=');
        if (p == std::string::npos)
            continue;
        const std::string key = l(t(line.substr(0, p)));
        const std::string value = t(line.substr(p + 1));
        try {
            if (key == "enabled") {
                const auto x = l(value);
                c.enabled = x == "1" || x == "true" || x == "yes";
            } else if (key == "output_dir")
                c.output_dir = value;
            else if (key == "segment_duration_seconds")
                c.segment_duration_seconds = static_cast<uint32_t>(std::stoul(value));
            else if (key == "segment_size_mb")
                c.segment_size_mb = static_cast<uint32_t>(std::stoul(value));
            else if (key == "max_queue_frames")
                c.max_queue_frames = std::stoul(value);
        } catch (const std::exception& e) {
            spdlog::error("[recording] invalid {}: {}", key, e.what());
            return false;
        }
    }
    return true;
}

bool Mp4Recorder::start(const RecordingConfig& c, int w, int h, int fps) {
    if (!c.enabled)
        return true;
    int sockets[2];
    if (socketpair(AF_UNIX, SOCK_SEQPACKET, 0, sockets) != 0) {
        spdlog::error("[recording] socketpair: {}", strerror(errno));
        return false;
    }
    pid_t pid = fork();
    if (pid < 0) {
        close(sockets[0]);
        close(sockets[1]);
        return false;
    }
    if (pid == 0) {
        close(sockets[0]);
        std::string fd = std::to_string(sockets[1]), width = std::to_string(w),
                    height = std::to_string(h), rate = std::to_string(fps),
                    duration = std::to_string(c.segment_duration_seconds),
                    size = std::to_string(c.segment_size_mb),
                    queue = std::to_string(c.max_queue_frames);
        execl("./mp4_recorder_worker", "mp4_recorder_worker", fd.c_str(), c.output_dir.c_str(),
              width.c_str(), height.c_str(), rate.c_str(), duration.c_str(), size.c_str(),
              queue.c_str(), nullptr);
        _exit(127);
    }
    close(sockets[1]);
    transport_fd_ = sockets[0];
    worker_pid_ = pid;
    int flags = fcntl(transport_fd_, F_GETFL, 0);
    fcntl(transport_fd_, F_SETFL, flags | O_NONBLOCK);
    spdlog::info("[recording] worker pid={} dir={} duration={}s size={}MB", pid, c.output_dir,
                 c.segment_duration_seconds, c.segment_size_mb);
    return true;
}
void Mp4Recorder::push_h264(const uint8_t* data, size_t size, uint64_t pts) {
    if (transport_fd_ < 0 || !data || !size || size > 4 * 1024 * 1024)
        return;
    std::vector<uint8_t> message(sizeof(WireHeader) + size);
    WireHeader header{pts, static_cast<uint32_t>(size), 0};
    memcpy(message.data(), &header, sizeof(header));
    memcpy(message.data() + sizeof(header), data, size);
    ssize_t sent = send(transport_fd_, message.data(), message.size(), MSG_DONTWAIT | MSG_NOSIGNAL);
    if (sent < 0 && errno != EAGAIN && errno != EWOULDBLOCK)
        spdlog::warn("[recording] worker transport: {}", strerror(errno));
}
void Mp4Recorder::stop() {
    if (transport_fd_ >= 0)
        close(transport_fd_);
    transport_fd_ = -1;
    if (worker_pid_ > 0) {
        int status = 0;
        waitpid(worker_pid_, &status, 0);
        spdlog::info("[recording] worker exited status={}", status);
    }
    worker_pid_ = -1;
}
