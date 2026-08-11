/* src/streaming/ZLMStreamer.cpp
 * ZLMStreamer 实现（源码级 C++ 集成）。
 *
 * 二次开发学习要点 —— ZLM 核心类协作关系：
 *
 *   TcpServer<RtspSession>     网络层：监听 RTSP 端口，每连接建一个 RtspSession
 *        │
 *        ▼  客户端 DESCRIBE 时
 *   MediaSource::findXXX()      从全局表查流（按 vhost/app/stream）
 *        │
 *        ▼  查到的是 muxer 内部创建的 RtspMediaSource
 *   MultiMediaSourceMuxer       多路复用器：一帧输入，多协议输出
 *        │ inputFrame(H264Frame)
 *        ├─→ RtspMediaSource   → RTP 打包 → 推给已连接的 RtspSession
 *        ├─→ HlsMaker          → 切 ts 片
 *        └─→ MP4/MediaSource   → 录制/其他协议
 *
 *   H264Track                  轨道：携带 SPS/PPS 等配置，生成 SDP 用
 *   H264Frame                  一帧数据（继承 FrameImp，含 _buffer/_dts/_pts）
 */

#include "ZLMStreamer.hpp"

#include <spdlog/spdlog.h>

/* =========================================================================
 * init()
 * =========================================================================
 * ZLM 的 EventPoller（事件循环线程池）是单例，首次构造 MultiMediaSourceMuxer
 * 或 TcpServer 时自动初始化，无需显式调用。
 * ========================================================================= */
bool ZLMStreamer::init(uint16_t rtsp_port) {
    rtsp_port_ = rtsp_port;
    spdlog::info("[zlm] 初始化 (源码级 C++ 集成), RTSP 端口 {}", rtsp_port_);
    return true;
}

/* =========================================================================
 * create_source()
 * ========================================================================= */
bool ZLMStreamer::create_source(const std::string& app, const std::string& stream) {
    app_ = app;
    stream_ = stream;

    /* 1. 创建多路复用器
     *
     * MultiMediaSourceMuxer 构造参数（ZLM master）：
     *   vhost / app / stream — 流的三段式标识
     *   duration             — 0 = 直播
     *   hls / mp4 / hls_type — 各协议开关
     *   rtsp / rtmp / fmp4 / ts — 各协议开关
     *
     * 创建后内部会向全局 MediaSource 表注册 RtspMediaSource 等，
     * 客户端 DESCRIBE 时通过 (vhost, app, stream) 三元组查到本流。*/
    mediakit::ProtocolOption option;
    option.enable_hls = false;
    option.enable_mp4 = false;
    option.enable_rtsp = true;
    option.enable_rtmp = false;
    option.enable_fmp4 = false;
    option.enable_ts = false;
    muxer_ = std::make_shared<mediakit::MultiMediaSourceMuxer>(
        mediakit::MediaTuple("__defaultVhost__", app, stream), 0.0f, option);

    /* 2. 注册 H.264 轨道
     *
     * H264Track 携带 SPS/PPS，用于：
     *   - 生成 RTSP 的 SDP 描述（a=rtpmap、sprop-parameter-sets）
     *   - 让客户端解码器初始化
     *
     * 这里先创建空 track。由于 MPP 编码设置了「每个 IDR 前内联 SPS/PPS」，
     * 首个 SPS/PPS 帧到达时 ZLM 会自动提取并填充 track 配置。*/
    track_ = mediakit::Factory::getTrackByCodecId(mediakit::CodecH264);
    if (!track_) {
        spdlog::error("[zlm] 无法创建 H.264 轨道");
        return false;
    }
    muxer_->addTrack(track_);

    /* addTrackCompleted() 通知 muxer：轨道添加完毕，可以开始分发。
     * 之后 inputFrame 才会真正向下分发到各协议 MediaSource。*/
    muxer_->addTrackCompleted();

    /* 3. 启动 RTSP 服务器
     *
     * TcpServer<RtspSession> 是模板：每来一个 TCP 连接就构造一个 RtspSession。
     * RtspSession 处理 OPTIONS/DESCRIBE/SETUP/PLAY 等 RTSP 方法。
     * start() 内部把监听 socket 注册到 EventPoller，非阻塞。*/
    rtsp_server_ = std::make_shared<toolkit::TcpServer>();
    try {
        rtsp_server_->start<mediakit::RtspSession>(rtsp_port_);
    } catch (const std::exception& ex) {
        spdlog::error("[zlm] RTSP 服务器启动失败 (端口 {})", rtsp_port_);
        spdlog::error("[zlm] {}", ex.what());
        return false;
    }

    spdlog::info("[zlm] 媒体源就绪");
    spdlog::info("[zlm]   RTSP: rtsp://<ip>:{}/{}/{}", rtsp_port_, app, stream);
    return true;
}

/* =========================================================================
 * push_h264()
 * =========================================================================
 * 构造 H264Frame 送入 muxer。H264Frame 继承 FrameImp，关键 public 成员：
 *   _buffer      std::string   NALU 数据（含起始码）
 *   _prefixSize  uint32_t      起始码长度（3 或 4）
 *   _dts / _pts  uint32_t      时间戳（毫秒）
 *
 * inputFrame 内部调用链（学习重点）：
 *   muxer->inputFrame(frame)
 *   → MultiMediaSourceMuxer::inputFrame()
 *   → 各子 muxer（RtspMediaSource::inputFrame 等）
 *   → H264RtpEncoder::inputFrame()  按 MTU 切片、打 RTP 头
 *   → RtspMediaSource::onWrite()    写环形缓冲，推给已连接的 RtspSession
 * ========================================================================= */
void ZLMStreamer::push_h264(const uint8_t* data, int len, uint64_t dts_ms, uint64_t pts_ms) {
    if (!muxer_)
        return;

    auto frame =
        mediakit::Factory::getFrameFromPtr(mediakit::CodecH264, reinterpret_cast<const char*>(data),
                                           static_cast<size_t>(len), dts_ms, pts_ms);
    if (frame) {
        muxer_->inputFrame(frame);
    }
}

void ZLMStreamer::start_gb28181_rtp(const std::string& dst_ip, uint16_t dst_port,
                                    const std::string& ssrc, bool tcp) {
    if (!muxer_)
        return;
    mediakit::MediaSourceEvent::SendRtpArgs args;
    args.data_type = mediakit::MediaSourceEvent::SendRtpArgs::kRtpPS;
    args.con_type = tcp ? mediakit::MediaSourceEvent::SendRtpArgs::kTcpActive
                        : mediakit::MediaSourceEvent::SendRtpArgs::kUdpActive;
    args.dst_url = dst_ip;
    args.dst_port = dst_port;
    args.ssrc = ssrc;
    args.pt = 96;
    muxer_->startSendRtp(
        args, [dst_ip, dst_port, ssrc](uint16_t local_port, const toolkit::SockException& ex) {
            if (ex)
                spdlog::error("[gb28181] RTP start failed ssrc={}: {}", ssrc, ex.what());
            else
                spdlog::info("[gb28181] PS/RTP {} -> {}:{} ssrc={}", local_port, dst_ip, dst_port,
                             ssrc);
        });
}

void ZLMStreamer::stop_gb28181_rtp(const std::string& ssrc) {
    if (muxer_)
        muxer_->stopSendRtp(ssrc);
}

/* =========================================================================
 * destroy()
 * ========================================================================= */
void ZLMStreamer::destroy() {
    if (rtsp_server_) {
        rtsp_server_.reset();
    }
    if (muxer_) {
        muxer_.reset();
    }
    track_.reset();
    spdlog::info("[zlm] 媒体源已销毁 ({}/{})", app_, stream_);
}
