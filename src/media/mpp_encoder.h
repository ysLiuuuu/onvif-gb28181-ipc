#pragma once

#include "media_factory.h"

#include <rk_mpi.h>

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

class MppH264Encoder {
public:
    ~MppH264Encoder();

    using Ptr = wd::MediaPtr<MppH264Encoder>;
    static Ptr create(uint32_t width, uint32_t height, uint32_t fps, uint32_t bitrate);

    MppH264Encoder(const MppH264Encoder&) = delete;
    MppH264Encoder& operator=(const MppH264Encoder&) = delete;

    std::vector<uint8_t> encode(uint64_t timestamp_us, bool& keyframe);

    int input_dma_fd() const;
    uint32_t input_stride() const { return hor_stride_; }
    uint32_t input_height_stride() const { return ver_stride_; }

private:
    MppH264Encoder(uint32_t width, uint32_t height, uint32_t fps, uint32_t bitrate);

    static bool contains_idr(const uint8_t* data, size_t length);

    uint32_t width_ = 0;
    uint32_t height_ = 0;
    uint32_t hor_stride_ = 0;
    uint32_t ver_stride_ = 0;
    MppBufferGroup group_ = nullptr;
    MppBuffer frame_buffer_ = nullptr;
    MppBuffer packet_buffer_ = nullptr;
    MppCtx context_ = nullptr;
    MppApi* api_ = nullptr;
    std::vector<uint8_t> header_;
    std::string error_;
};
