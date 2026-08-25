/* src/streaming/StreamingServer.cpp
 * StreamingServer 实现（ZLMediaKit 版，替代 Live555）。
 */

#include "StreamingServer.hpp"
#include "mpp_encoder.h"
#include "rga_converter.h"
#include "v4l2_capture.h"

#include <spdlog/spdlog.h>
#include <chrono>

/* =========================================================================
 * camera_thread_func
 * 采集 → 编码 → 直接调用 ZLMStreamer::push_h264()
 * 不再需要共享队列（ZLMStreamer 内部线程安全）
 * ========================================================================= */
void StreamingServer::camera_thread_func(const StreamingConfig& cfg) {
    spdlog::info("[camera] 线程启动 ({}x{} @{}fps)", cfg.width, cfg.height, cfg.fps);

    auto capture = V4l2Capture::create(cfg.device_path, cfg.width, cfg.height, cfg.fps);
    if (!capture) {
        spdlog::error("[camera] V4L2 采集器初始化失败");
        running_.store(false);
        return;
    }

    if (capture->width() != static_cast<uint32_t>(cfg.width) ||
        capture->height() != static_cast<uint32_t>(cfg.height)) {
        spdlog::error("[camera] V4L2 实际分辨率为 {}x{}，与配置的 {}x{} 不一致",
                      capture->width(), capture->height(), cfg.width, cfg.height);
        running_.store(false);
        return;
    }

    auto encoder = MppH264Encoder::create(capture->width(), capture->height(), cfg.fps,
                                          cfg.bps_target);
    if (!encoder) {
        spdlog::error("[camera] MPP H.264 编码器初始化失败");
        running_.store(false);
        return;
    }

    auto converter = RgaConverter::create(capture->width(), capture->height());
    if (!converter) {
        spdlog::error("[camera] RGA 转换器初始化失败");
        running_.store(false);
        return;
    }

    spdlog::info("[camera] 编码器就绪，开始采集循环");

    uint64_t encoded = 0;
    uint64_t capture_us = 0;
    uint64_t encode_us = 0;

    while (running_.load()) {
        auto capture_begin = std::chrono::steady_clock::now();
        uint32_t index = 0;
        const bool dequeued = capture->dequeue(index, 1000);
        capture_us += std::chrono::duration_cast<std::chrono::microseconds>(
                          std::chrono::steady_clock::now() - capture_begin)
                          .count();
        if (!dequeued)
            continue;

        const uint64_t timestamp_us = static_cast<uint64_t>(
            std::chrono::duration_cast<std::chrono::microseconds>(
                std::chrono::steady_clock::now().time_since_epoch())
                .count());
        auto encode_begin = std::chrono::steady_clock::now();
        const bool converted = converter->bgr_to_nv12(
            capture->dma_fd(index), capture->pixel_stride(), encoder->input_dma_fd(),
            encoder->input_stride(), encoder->input_height_stride());
        bool keyframe = false;
        auto packet = converted ? encoder->encode(timestamp_us, keyframe)
                                : std::vector<uint8_t>();
        encode_us += std::chrono::duration_cast<std::chrono::microseconds>(
                         std::chrono::steady_clock::now() - encode_begin)
                         .count();

        const bool queued = capture->queue(index);
        if (!queued) {
            spdlog::error("[camera] V4L2 缓冲区归还失败");
            running_.store(false);
            break;
        }

        if (packet.empty()) {
            spdlog::warn("[camera] BGR->NV12 转换或 H.264 编码失败");
            continue;
        }

        /* 目标 media 模块使用微秒时间戳；ZLM 和录像接口使用毫秒。 */
        const uint64_t timestamp_ms = timestamp_us / 1000;
        streamer_.push_h264(packet.data(), static_cast<int>(packet.size()), timestamp_ms,
                            timestamp_ms);
        recorder_.push_h264(packet.data(), static_cast<int>(packet.size()), timestamp_ms);
        ++encoded;

        if (encoded % 100 == 0) {
            spdlog::info("[camera] 已编码 {} 帧，平均采集 {:.1f}ms，平均转换+编码 {:.1f}ms",
                         encoded, capture_us / 100000.0, encode_us / 100000.0);
            capture_us = 0;
            encode_us = 0;
        }
    }

    spdlog::info("[camera] 线程退出（编码 {} 帧）", encoded);
}

/* =========================================================================
 * start / stop
 * ========================================================================= */
bool StreamingServer::start(const std::string& /*bind_ip*/, const StreamingConfig& cfg) {
    if (running_.load()) {
        spdlog::warn("[streaming] 已在运行");
        return true;
    }

    /* 1. 初始化 ZLMediaKit（记录 RTSP 端口，EventPoller 首次使用自动起线程池）*/
    if (!streamer_.init(cfg.rtsp_port)) {
        spdlog::error("[streaming] ZLMediaKit 初始化失败");
        return false;
    }

    /* 2. 创建媒体源（注册 ONVIF 所需的 RTSP 服务） */
    if (!streamer_.create_source(cfg.zlm_app, cfg.zlm_stream)) {
        spdlog::error("[streaming] 创建媒体源失败");
        return false;
    }

    active_width_ = cfg.width;
    active_height_ = cfg.height;
    active_fps_ = cfg.fps;
    running_.store(true);

    /* 3. 启动 camera 采集+编码线程 */
    camera_thread_ = std::thread(&StreamingServer::camera_thread_func, this, cfg);

    spdlog::info("[streaming] 启动完成");
    spdlog::info("[streaming]   RTSP : rtsp://<ip>:{}/{}/{}", cfg.rtsp_port, cfg.zlm_app,
                 cfg.zlm_stream);
    return true;
}

void StreamingServer::stop() {
    const bool was_running = running_.exchange(false);
    if (camera_thread_.joinable())
        camera_thread_.join();
    recorder_.stop();
    if (!was_running)
        return;
    streamer_.destroy();
    spdlog::info("[streaming] 已停止");
}
