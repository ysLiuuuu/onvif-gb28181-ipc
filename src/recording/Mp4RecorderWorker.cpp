#include "Mp4Recorder.hpp"
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <sys/socket.h>
#include <unistd.h>
#include <vector>

extern "C" void* mp4_recorder_create(const RecordingConfig*, int, int, int);
extern "C" void mp4_recorder_push(void*, const uint8_t*, size_t, uint64_t);
extern "C" void mp4_recorder_destroy(void*);
struct WireHeader {
    uint64_t pts_ms;
    uint32_t size;
    uint32_t reserved;
};

int main(int argc, char** argv) {
    if (argc != 9)
        return 2;
    int fd = std::atoi(argv[1]);
    RecordingConfig c;
    c.enabled = true;
    c.output_dir = argv[2];
    int w = std::atoi(argv[3]), h = std::atoi(argv[4]), fps = std::atoi(argv[5]);
    c.segment_duration_seconds = std::strtoul(argv[6], nullptr, 10);
    c.segment_size_mb = std::strtoul(argv[7], nullptr, 10);
    c.max_queue_frames = std::strtoul(argv[8], nullptr, 10);
    void* recorder = mp4_recorder_create(&c, w, h, fps);
    if (!recorder)
        return 3;
    std::vector<uint8_t> message(4 * 1024 * 1024 + sizeof(WireHeader));
    for (;;) {
        ssize_t n = recv(fd, message.data(), message.size(), 0);
        if (n <= 0)
            break;
        if (static_cast<size_t>(n) < sizeof(WireHeader))
            continue;
        WireHeader header{};
        memcpy(&header, message.data(), sizeof(header));
        if (header.size + sizeof(header) != static_cast<size_t>(n))
            continue;
        mp4_recorder_push(recorder, message.data() + sizeof(header), header.size, header.pts_ms);
    }
    close(fd);
    mp4_recorder_destroy(recorder);
    return 0;
}
