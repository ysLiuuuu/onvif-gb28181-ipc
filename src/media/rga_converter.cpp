#include "rga_converter.h"

#include <cstddef>
#include <cstring>
#include <im2d.h>

#include <iostream>
#include <string>

RgaConverter::Ptr RgaConverter::create(uint32_t width, uint32_t height)
{
    return Ptr(new RgaConverter(width, height));
}

bool RgaConverter::bgr_to_nv12(int source_fd, uint32_t source_stride,
                                int destination_fd, uint32_t destination_stride,
                                uint32_t destination_height_stride)
{
    rga_buffer_t source = wrapbuffer_fd(source_fd, width_, height_, RK_FORMAT_BGR_888,
                                        static_cast<int>(source_stride),
                                        static_cast<int>(height_));
    rga_buffer_t destination = wrapbuffer_fd(destination_fd, width_, height_,
                                             RK_FORMAT_YCbCr_420_SP,
                                             static_cast<int>(destination_stride),
                                             static_cast<int>(destination_height_stride));
    IM_STATUS status = imcvtcolor(source, destination, RK_FORMAT_BGR_888,
                                  RK_FORMAT_YCbCr_420_SP);
    if (status != IM_STATUS_SUCCESS) {
        std::cerr << "RGA BGR->NV12 失败: " << imStrError(status) << "\n";
        return false;
    }
    return true;
}
