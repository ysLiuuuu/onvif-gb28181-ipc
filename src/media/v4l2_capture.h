#pragma once

#include "media_factory.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

class V4l2Capture {
public:
    ~V4l2Capture();

    using Ptr = wd::MediaPtr<V4l2Capture>;
    static Ptr create(const std::string& device, uint32_t width, uint32_t height,
                      uint32_t fps);

    V4l2Capture(const V4l2Capture&) = delete;
    V4l2Capture& operator=(const V4l2Capture&) = delete;

    bool dequeue(uint32_t& index, int timeout_ms);
    bool queue(uint32_t index);

    int dma_fd(uint32_t index) const;
    uint32_t width() const { return width_; }
    uint32_t height() const { return height_; }
    uint32_t pixel_stride() const { return bytes_per_line_ / 3; }

private:
    V4l2Capture(const std::string& device, uint32_t width, uint32_t height,
                uint32_t fps);

    struct CaptureBuffer {
        void* map = nullptr;
        size_t length = 0;
        int dma_fd = -1;
    };

    int fd_ = -1;
    bool streaming_ = false;
    uint32_t width_ = 0;
    uint32_t height_ = 0;
    uint32_t bytes_per_line_ = 0;
    std::vector<CaptureBuffer> buffers_;
    std::string error_;
};
