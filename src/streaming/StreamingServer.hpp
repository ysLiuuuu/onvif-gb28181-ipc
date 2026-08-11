/* src/streaming/StreamingServer.hpp
 * StreamingServer — 摄像头采集/编码 + ZLMediaKit 推流封装层。
 *
 * 架构（替换 Live555 之后）：
 *   std::thread camera_thread — V4L2 采集 → MPP H.264 编码
 *                                → ZLMStreamer::push_h264() 直接送帧
 *   ZLMediaKit 内部线程池    — 处理 ONVIF 客户端使用的 RTSP 视频
 *
 * 不再需要共享队列和 Live555 事件循环线程。
 * ZLMStreamer 的 push_h264() 是线程安全的，可从 camera 线程直接调用。
 */
#pragma once

#include <string>
#include <thread>
#include <atomic>

#include "RockchipCamera.hpp"
#include "CameraConfig.h"
#include "ZLMStreamer.hpp"
#include "Mp4Recorder.hpp"

struct StreamingConfig {
    /* 摄像头参数 */
    std::string device_path  = CAM_DEVICE_PATH;
    int         width        = CAM_WIDTH;
    int         height       = CAM_HEIGHT;
    int         fps          = CAM_FPS;
    int         buffer_count = CAM_BUFFER_COUNT;
    int         bps_target   = CAM_BPS_TARGET;
    int         bps_max      = CAM_BPS_MAX;
    int         bps_min      = CAM_BPS_MIN;
    int         gop          = CAM_GOP;
    /* ZLMediaKit 流参数 */
    int         rtsp_port       = RTSP_PORT;
    std::string zlm_app         = "live";
    std::string zlm_stream      = "main";
    RecordingConfig recording;
};

class StreamingServer {
public:
    StreamingServer()  = default;
    ~StreamingServer() { stop(); }

    StreamingServer(const StreamingServer&)            = delete;
    StreamingServer& operator=(const StreamingServer&) = delete;

    /* 启动 ZLMediaKit 环境 + camera 采集线程 */
    bool start(const std::string& bind_ip, const StreamingConfig& cfg);
    bool start_recording(const RecordingConfig& config) {
        return recorder_.start(config, active_width_, active_height_, active_fps_);
    }

    /* 停止所有线程，安全幂等 */
    void stop();

    bool is_running() const { return running_.load(); }
    void start_gb28181_rtp(const std::string &ip, uint16_t port,
                           const std::string &ssrc, bool tcp) {
        streamer_.start_gb28181_rtp(ip, port, ssrc, tcp);
    }
    void stop_gb28181_rtp(const std::string &ssrc) { streamer_.stop_gb28181_rtp(ssrc); }

private:
    void camera_thread_func(const StreamingConfig& cfg);

    std::atomic<bool> running_{false};
    std::thread       camera_thread_;
    ZLMStreamer       streamer_;
    Mp4Recorder       recorder_;
    int active_width_ = 0;
    int active_height_ = 0;
    int active_fps_ = 0;
};
