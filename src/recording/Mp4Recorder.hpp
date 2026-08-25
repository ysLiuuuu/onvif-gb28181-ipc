#pragma once
#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "config/Config.h"

struct AVFormatContext;
struct AVStream;

class Mp4Recorder {
  public:
    ~Mp4Recorder();
    bool start(const RecordingConfig&, int width, int height, int fps);
    void push_h264(const uint8_t*, size_t, uint64_t pts_ms);
    void stop();

  private:
    struct Frame {
        std::vector<uint8_t> data;
        uint64_t pts_ms;
        bool key;
    };
    void worker();
    void update_parameter_sets(const Frame&);
    bool open_segment(uint64_t);
    bool write_frame(const Frame&);
    bool should_rotate(uint64_t) const;
    void close_segment();
    RecordingConfig config_;
    int width_ = 0, height_ = 0, fps_ = 25;
    std::atomic<bool> running_{false};
    std::thread thread_;
    std::mutex mutex_;
    std::condition_variable condition_;
    std::deque<Frame> queue_;
    uint64_t dropped_ = 0;
    AVFormatContext* format_ = nullptr;
    AVStream* stream_ = nullptr;
    std::vector<uint8_t> sps_, pps_;
    uint64_t first_pts_ms_ = 0, sequence_ = 0;
    std::string partial_path_, final_path_;
    int transport_fd_ = -1;
    int worker_pid_ = -1;
};
