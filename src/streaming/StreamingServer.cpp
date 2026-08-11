/* src/streaming/StreamingServer.cpp
 * StreamingServer 实现（ZLMediaKit 版，替代 Live555）。
 */

#include "StreamingServer.hpp"
#include "RockchipCamera.hpp"
#include "CameraConfig.h"
#include <spdlog/spdlog.h>
#include <chrono>

static constexpr int MAX_QUEUE_DEPTH = 10; /* 丢帧阈值（帧数） */

/* ── encoder config callback ──────────────────────────────── */
static void encoder_config(MppEncCfg& cfg,
                            int w, int h, int fps,
                            int bps_t, int bps_max, int bps_min, int gop)
{
    mpp_enc_cfg_set_s32(cfg, "prep:width",       w);
    mpp_enc_cfg_set_s32(cfg, "prep:height",      h);
    mpp_enc_cfg_set_s32(cfg, "prep:format",      MPP_FMT_YUV420SP);
    mpp_enc_cfg_set_s32(cfg, "prep:hor_stride",  ((w + 15) / 16) * 16);
    mpp_enc_cfg_set_s32(cfg, "prep:ver_stride",  h);
    mpp_enc_cfg_set_s32(cfg, "rc:mode",          MPP_ENC_RC_MODE_VBR);
    mpp_enc_cfg_set_s32(cfg, "rc:bps_target",    bps_t);
    mpp_enc_cfg_set_s32(cfg, "rc:bps_max",       bps_max);
    mpp_enc_cfg_set_s32(cfg, "rc:bps_min",       bps_min);
    mpp_enc_cfg_set_s32(cfg, "rc:fps_in_num",    fps);
    mpp_enc_cfg_set_s32(cfg, "rc:fps_in_denom",  1);
    mpp_enc_cfg_set_s32(cfg, "rc:fps_out_num",   fps);
    mpp_enc_cfg_set_s32(cfg, "rc:fps_out_denom", 1);
    mpp_enc_cfg_set_s32(cfg, "rc:gop",           gop);
}

/* =========================================================================
 * camera_thread_func
 * 采集 → 编码 → 直接调用 ZLMStreamer::push_h264()
 * 不再需要共享队列（ZLMStreamer 内部线程安全）
 * ========================================================================= */
void StreamingServer::camera_thread_func(const StreamingConfig& cfg)
{
    spdlog::info("[camera] 线程启动 ({}x{} @{}fps)", cfg.width, cfg.height, cfg.fps);

    auto camera = std::make_unique<RockchipCamera>();
    if (!camera->init(cfg.width, cfg.height, cfg.device_path,
                      cfg.buffer_count, MPP_FMT_YUV422_YUYV, cfg.fps)) {
        spdlog::error("[camera] 初始化失败");
        running_.store(false);
        return;
    }

    auto config_fn = [&](MppEncCfg& c) {
        encoder_config(c, cfg.width, cfg.height, cfg.fps,
                       cfg.bps_target, cfg.bps_max, cfg.bps_min, cfg.gop);
    };
    if (!camera->config(config_fn)) {
        spdlog::error("[camera] 编码器配置失败");
        running_.store(false);
        return;
    }

    spdlog::info("[camera] 编码器就绪，开始采集循环");

    uint64_t frame_idx = 0;
    uint64_t encoded   = 0;
    uint64_t capture_us = 0;
    uint64_t encode_us = 0;

    while (running_.load()) {
        auto capture_begin = std::chrono::steady_clock::now();
        auto frame = camera->capture(true);
        capture_us += std::chrono::duration_cast<std::chrono::microseconds>(
                          std::chrono::steady_clock::now() - capture_begin).count();
        if (!frame) { ++frame_idx; continue; }

        auto encode_begin = std::chrono::steady_clock::now();
        auto packet = camera->encode(*frame);
        encode_us += std::chrono::duration_cast<std::chrono::microseconds>(
                         std::chrono::steady_clock::now() - encode_begin).count();
        if (!packet || packet->length <= 0) { ++frame_idx; continue; }

        /* 时间戳：基于帧号推算（毫秒） */
        uint64_t dts_ms = frame_idx * 1000 / static_cast<uint64_t>(cfg.fps);

        /* 直接送帧给 ZLMediaKit，无需队列 */
        streamer_.push_h264(packet->data.data(), packet->length,
                            dts_ms, dts_ms);
        recorder_.push_h264(packet->data.data(), packet->length, dts_ms);
        ++encoded;
        ++frame_idx;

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
bool StreamingServer::start(const std::string& /*bind_ip*/,
                             const StreamingConfig& cfg)
{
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
    spdlog::info("[streaming]   RTSP : rtsp://<ip>:{}/{}/{}",
                 cfg.rtsp_port, cfg.zlm_app, cfg.zlm_stream);
    return true;
}

void StreamingServer::stop()
{
    if (!running_.exchange(false)) {
        recorder_.stop();
        return;
    }
    if (camera_thread_.joinable()) camera_thread_.join();
    recorder_.stop();
    streamer_.destroy();
    spdlog::info("[streaming] 已停止");
}
