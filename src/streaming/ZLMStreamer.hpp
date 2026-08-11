/* src/streaming/ZLMStreamer.hpp
 * ZLMStreamer — 基于 ZLMediaKit C++ 源码类的 H.264 推流封装（层次②）。
 *
 * 替代之前的 C API (mk_media_*) 方案，直接使用 ZLM 核心类：
 *
 *   MultiMediaSourceMuxer  — 多路复用器，一帧输入自动分发到 RTSP/HLS/fMP4/TS
 *   H264Frame / H264Track  — H.264 帧与轨道的 C++ 表示
 *   TcpServer<RtspSession> — RTSP 服务器，监听端口接受客户端拉流
 *
 * 数据流：
 *   camera 线程 → push_h264()
 *                  → 构造 H264Frame（含起始码的 NALU）
 *                  → muxer_->inputFrame(frame)
 *                  → MultiMediaSourceMuxer 内部自动：
 *                       RtspMediaSource::inputFrame()  (RTSP 客户端拉流)
 *                       HlsMaker::inputFrame()         (HLS 切片)
 *                       MultiMediaSource 注册到全局 MediaSource 表
 *
 *   客户端连接 rtsp://ip:port/<app>/<stream>
 *     → TcpServer 接受连接 → RtspSession
 *     → DESCRIBE 时从 MediaSource 表找到 muxer 注册的流
 *     → 返回 SDP → PLAY → 拉取 RTP 包
 *
 * 公开接口与原 C API 版本保持一致，StreamingServer.cpp 无需改动。
 */
#pragma once

#include <cstdint>
#include <memory>
#include <string>

/* ── ZLMediaKit C++ 头文件 ───────────────────────────────────
 * 这些头文件来自 ZLM 源码树（third_party/ZLMediaKit-src/src/），
 * 由 build_zlm.sh 拉取。CMakeLists.txt 配置 include 路径。*/
#include "Common/MultiMediaSourceMuxer.h"   // 多路复用器
#include "Extension/Factory.h"              // H264 Track/Frame 工厂
#include "Network/TcpServer.h"              // TcpServer 模板
#include "Rtsp/RtspSession.h"               // RTSP 会话

class ZLMStreamer {
public:
    ZLMStreamer()  = default;
    ~ZLMStreamer() { destroy(); }

    ZLMStreamer(const ZLMStreamer&)            = delete;
    ZLMStreamer& operator=(const ZLMStreamer&) = delete;

    /*
     * init() — 初始化（EventPoller 线程池为 ZLM 单例，首次使用自动创建）。
     * rtsp_port: RTSP 服务器监听端口（在 create_source 时启动）。
     */
    bool init(uint16_t rtsp_port = 8554);

    /*
     * create_source() — 创建媒体源并启动 RTSP 服务器。
     * app/stream: 流标识，对应 rtsp://ip:port/<app>/<stream>
     */
    bool create_source(const std::string& app, const std::string& stream);

    /*
     * push_h264() — 推送一帧 H.264（含起始码 0x00000001）。
     * 线程安全：可从 camera 线程直接调用，ZLM 内部用 EventPoller 异步处理。
     */
    void push_h264(const uint8_t* data, int len,
                   uint64_t dts_ms, uint64_t pts_ms);

    void start_gb28181_rtp(const std::string &dst_ip, uint16_t dst_port,
                           const std::string &ssrc, bool tcp);
    void stop_gb28181_rtp(const std::string &ssrc);

    /* 销毁，安全幂等 */
    void destroy();

    bool is_ready() const { return muxer_ != nullptr; }

private:
    /* ZLM 核心对象（均用 shared_ptr 管理，析构自动释放）
     * ZLM 的类在全局命名空间，直接用即可。*/
    mediakit::MultiMediaSourceMuxer::Ptr                 muxer_;
    mediakit::Track::Ptr                                 track_;
    toolkit::TcpServer::Ptr                                  rtsp_server_;

    uint16_t    rtsp_port_ = 8554;
    std::string app_;
    std::string stream_;
};
