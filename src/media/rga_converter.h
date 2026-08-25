#pragma once

#include "media_factory.h"

#include <cstdint>
#include <string>

class RgaConverter {
public:
    using Ptr = wd::MediaPtr<RgaConverter>;
    static Ptr create(uint32_t width, uint32_t height);

    bool bgr_to_nv12(int source_fd, uint32_t source_stride,
                     int destination_fd, uint32_t destination_stride,
                     uint32_t destination_height_stride);

private:
    RgaConverter(uint32_t width, uint32_t height)
        : width_(width), height_(height) {}

    uint32_t width_;
    uint32_t height_;
};
