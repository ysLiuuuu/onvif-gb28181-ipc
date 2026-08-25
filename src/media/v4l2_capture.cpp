#include "v4l2_capture.h"

#include <linux/videodev2.h>

#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <iostream>
#include <poll.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

V4l2Capture::Ptr V4l2Capture::create(const std::string& device, uint32_t width,
                                      uint32_t height, uint32_t fps)
{
    Ptr capture(new V4l2Capture(device, width, height, fps));
    if (capture->fd_ < 0 || !capture->streaming_) {
        std::cerr << capture->error_ << "\n";
        capture.reset();
    }
    return capture;
}

V4l2Capture::V4l2Capture(const std::string& device, uint32_t width,
                         uint32_t height, uint32_t fps)
{
    // 以非阻塞方式打开 V4L2 设备，后续通过 poll 等待新帧。
    fd_ = open(device.c_str(), O_RDWR | O_NONBLOCK | O_CLOEXEC);
    if (fd_ < 0) {
        error_ = "打开 " + device + " 失败: " + std::strerror(errno);
        return;
    }

    // 查询设备能力，确认设备支持多平面采集和流式采集。
    v4l2_capability capability{};
    if (ioctl(fd_, VIDIOC_QUERYCAP, &capability) < 0 ||
        !(capability.device_caps & V4L2_CAP_VIDEO_CAPTURE_MPLANE) ||
        !(capability.device_caps & V4L2_CAP_STREAMING)) {
        error_ = "设备不支持多平面流式采集";
        return;
    }

    // 设置采集格式：多平面类型、BGR24 像素格式和指定的分辨率。
    v4l2_format format{};
    format.type = V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE;
    format.fmt.pix_mp.width = width;
    format.fmt.pix_mp.height = height;
    format.fmt.pix_mp.pixelformat = V4L2_PIX_FMT_BGR24;
    format.fmt.pix_mp.field = V4L2_FIELD_NONE;
    if (ioctl(fd_, VIDIOC_S_FMT, &format) < 0) {
        error_ = std::string("VIDIOC_S_FMT 失败: ") + std::strerror(errno);
        return;
    }
    if (format.fmt.pix_mp.pixelformat != V4L2_PIX_FMT_BGR24 ||
        format.fmt.pix_mp.num_planes != 1) {
        error_ = "HDMI RX 未接受 BGR24 单平面格式";
        return;
    }

    // 保存驱动最终接受的分辨率和每行字节数。
    width_ = format.fmt.pix_mp.width;
    height_ = format.fmt.pix_mp.height;
    bytes_per_line_ = format.fmt.pix_mp.plane_fmt[0].bytesperline;
    if (bytes_per_line_ < width_ * 3 || bytes_per_line_ % 3) {
        error_ = "BGR24 行跨度无效";
        return;
    }

    // 设置摄像头期望的采集帧率。
    v4l2_streamparm parameters{};
    parameters.type = V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE;
    parameters.parm.capture.timeperframe.numerator = 1;
    parameters.parm.capture.timeperframe.denominator = fps;
    ioctl(fd_, VIDIOC_S_PARM, &parameters);

    // 向驱动申请 4 个 MMAP 类型的采集缓冲区。
    v4l2_requestbuffers request{};
    request.count = 4;
    request.type = V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE;
    request.memory = V4L2_MEMORY_MMAP;
    if (ioctl(fd_, VIDIOC_REQBUFS, &request) < 0 || request.count < 2) {
        error_ = std::string("申请 V4L2 缓冲失败: ") + std::strerror(errno);
        return;
    }
    buffers_.resize(request.count);

    // 查询、映射并导出每一个采集缓冲区。
    for (uint32_t i = 0; i < request.count; ++i) {
        v4l2_plane plane{};
        v4l2_buffer buffer{};
        buffer.type = request.type;
        buffer.memory = request.memory;
        buffer.index = i;
        buffer.length = 1;
        buffer.m.planes = &plane;

        // 获取当前缓冲区的长度和物理映射偏移。
        if (ioctl(fd_, VIDIOC_QUERYBUF, &buffer) < 0) {
            error_ = "VIDIOC_QUERYBUF 失败";
            return;
        }

        // 将 V4L2 缓冲区映射到用户空间，便于访问和管理缓冲区。
        buffers_[i].length = plane.length;
        buffers_[i].map = mmap(nullptr, plane.length, PROT_READ | PROT_WRITE,
                               MAP_SHARED, fd_, plane.m.mem_offset);
        if (buffers_[i].map == MAP_FAILED) {
            buffers_[i].map = nullptr;
            error_ = std::string("mmap V4L2 缓冲失败: ") + std::strerror(errno);
            return;
        }

        v4l2_exportbuffer export_buffer{};
        export_buffer.type = request.type;
        export_buffer.index = i;
        export_buffer.plane = 0;
        export_buffer.flags = O_CLOEXEC;

        // 将当前 V4L2 缓冲区导出为 DMA-BUF 文件描述符，供 RGA 使用。
        if (ioctl(fd_, VIDIOC_EXPBUF, &export_buffer) < 0) {
            error_ = std::string("导出采集 DMA-BUF 失败: ") + std::strerror(errno);
            return;
        }
        buffers_[i].dma_fd = export_buffer.fd;

        // 将缓冲区放回驱动队列，等待摄像头填充图像数据。
        if (!queue(i)) return;
    }

    // 启动视频流，摄像头开始向已排队的缓冲区写入图像。
    v4l2_buf_type type = V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE;
    if (ioctl(fd_, VIDIOC_STREAMON, &type) < 0) {
        error_ = std::string("VIDIOC_STREAMON 失败: ") + std::strerror(errno);
        return;
    }
    streaming_ = true;
}

V4l2Capture::~V4l2Capture()
{
    if (fd_ >= 0 && streaming_) {
        v4l2_buf_type type = V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE;
        ioctl(fd_, VIDIOC_STREAMOFF, &type);
    }
    for (auto& buffer : buffers_) {
        if (buffer.dma_fd >= 0) close(buffer.dma_fd);
        if (buffer.map) munmap(buffer.map, buffer.length);
    }
    if (fd_ >= 0) close(fd_);
}

bool V4l2Capture::dequeue(uint32_t& index, int timeout_ms)
{
    if (fd_ < 0 || !streaming_) return false;
    pollfd descriptor{fd_, POLLIN, 0};
    int result;
    do {
        result = poll(&descriptor, 1, timeout_ms);
    } while (result < 0 && errno == EINTR);
    if (result < 0) {
        error_ = std::string("等待 V4L2 帧失败: ") + std::strerror(errno);
        std::cerr << error_ << "\n";
        return false;
    }
    if (result == 0) return false;

    v4l2_plane plane{};
    v4l2_buffer buffer{};
    buffer.type = V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE;
    buffer.memory = V4L2_MEMORY_MMAP;
    buffer.length = 1;
    buffer.m.planes = &plane;
    if (ioctl(fd_, VIDIOC_DQBUF, &buffer) < 0) {
        if (errno == EAGAIN) return false;
        error_ = std::string("VIDIOC_DQBUF 失败: ") + std::strerror(errno);
        std::cerr << error_ << "\n";
        return false;
    }
    index = buffer.index;
    return true;
}

bool V4l2Capture::queue(uint32_t index)
{
    if (fd_ < 0 || index >= buffers_.size()) {
        error_ = "V4L2 缓冲区编号无效";
        std::cerr << error_ << "\n";
        return false;
    }
    v4l2_plane plane{};
    plane.length = buffers_[index].length;
    v4l2_buffer buffer{};
    buffer.type = V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE;
    buffer.memory = V4L2_MEMORY_MMAP;
    buffer.index = index;
    buffer.length = 1;
    buffer.m.planes = &plane;
    if (ioctl(fd_, VIDIOC_QBUF, &buffer) < 0) {
        error_ = std::string("VIDIOC_QBUF 失败: ") + std::strerror(errno);
        std::cerr << error_ << "\n";
        return false;
    }
    return true;
}

int V4l2Capture::dma_fd(uint32_t index) const
{
    if (index >= buffers_.size()) return -1;
    return buffers_[index].dma_fd;
}
