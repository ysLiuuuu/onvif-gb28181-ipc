#include "mpp_encoder.h"

#include <rk_mpi.h>

#include <iostream>

namespace {

uint32_t align_up(uint32_t value, uint32_t alignment)
{
    return (value + alignment - 1) & ~(alignment - 1);
}

}  // namespace

MppH264Encoder::Ptr MppH264Encoder::create(uint32_t width, uint32_t height,
                                            uint32_t fps, uint32_t bitrate)
{
    Ptr encoder(new MppH264Encoder(width, height, fps, bitrate));
    if (!encoder->error_.empty()) {
        std::cerr << encoder->error_ << "\n";
        encoder.reset();
    }
    return encoder;
}

MppH264Encoder::MppH264Encoder(uint32_t width, uint32_t height, uint32_t fps,
                               uint32_t bitrate)
    : width_(width), height_(height), hor_stride_(align_up(width, 16)),
      ver_stride_(align_up(height, 16))
{
    // MPP 编码器要求输入缓冲区的宽高必须是 16 的倍数。
    const size_t frame_size = static_cast<size_t>(hor_stride_) * ver_stride_ * 3 / 2;

    // 创建 MPP 编码器上下文、缓冲池和输出包缓冲。
    if (mpp_buffer_group_get_internal(&group_, MPP_BUFFER_TYPE_DRM) != MPP_OK ||
        mpp_buffer_get(group_, &frame_buffer_, frame_size) != MPP_OK ||
        mpp_buffer_get(group_, &packet_buffer_, width * height) != MPP_OK) {
        error_ = "申请 MPP 编码缓冲失败";
        return;
    }

    // 初始化 MPP H.264 编码器。
    if (mpp_create(&context_, &api_) != MPP_OK) {
        error_ = "mpp_create 编码器失败";
        return;
    }

    // 设置 MPP 输出等待方式为阻塞等待 编码输出还没有准备好时，调用方会等待，而不是立即返回
    MppPollType timeout = MPP_POLL_BLOCK;
    if (api_->control(context_, MPP_SET_OUTPUT_TIMEOUT, &timeout) != MPP_OK ||
        mpp_init(context_, MPP_CTX_ENC, MPP_VIDEO_CodingAVC) != MPP_OK) {
        error_ = "mpp_init H.264 编码器失败";
        return;
    }

    // 配置 MPP H.264 编码器参数。
    MppEncCfg config = nullptr;
    if (mpp_enc_cfg_init(&config) != MPP_OK ||
        api_->control(context_, MPP_ENC_GET_CFG, config) != MPP_OK) {
        if (config) mpp_enc_cfg_deinit(config);
        error_ = "读取 MPP 编码配置失败";
        return;
    }
    mpp_enc_cfg_set_s32(config, "codec:type", MPP_VIDEO_CodingAVC);
    mpp_enc_cfg_set_s32(config, "prep:width", width_);
    mpp_enc_cfg_set_s32(config, "prep:height", height_);
    mpp_enc_cfg_set_s32(config, "prep:hor_stride", hor_stride_);
    mpp_enc_cfg_set_s32(config, "prep:ver_stride", ver_stride_);
    mpp_enc_cfg_set_s32(config, "prep:format", MPP_FMT_YUV420SP);
    mpp_enc_cfg_set_s32(config, "prep:range", MPP_FRAME_RANGE_MPEG);
    mpp_enc_cfg_set_s32(config, "rc:mode", MPP_ENC_RC_MODE_CBR);
    mpp_enc_cfg_set_s32(config, "rc:fps_in_flex", 0);
    mpp_enc_cfg_set_s32(config, "rc:fps_in_num", fps);
    mpp_enc_cfg_set_s32(config, "rc:fps_in_denom", 1);
    mpp_enc_cfg_set_s32(config, "rc:fps_out_flex", 0);
    mpp_enc_cfg_set_s32(config, "rc:fps_out_num", fps);
    mpp_enc_cfg_set_s32(config, "rc:fps_out_denom", 1);
    mpp_enc_cfg_set_s32(config, "rc:bps_target", bitrate);
    mpp_enc_cfg_set_s32(config, "rc:bps_max", bitrate * 17 / 16);
    mpp_enc_cfg_set_s32(config, "rc:bps_min", bitrate * 15 / 16);
    mpp_enc_cfg_set_s32(config, "rc:qp_init", -1);
    mpp_enc_cfg_set_s32(config, "rc:qp_max", 48);
    mpp_enc_cfg_set_s32(config, "rc:qp_min", 10);
    mpp_enc_cfg_set_s32(config, "rc:qp_max_i", 48);
    mpp_enc_cfg_set_s32(config, "rc:qp_min_i", 10);
    mpp_enc_cfg_set_s32(config, "rc:qp_ip", 2);
    mpp_enc_cfg_set_s32(config, "rc:gop", fps);
    mpp_enc_cfg_set_s32(config, "h264:profile", 100);
    mpp_enc_cfg_set_s32(config, "h264:level", fps > 30 ? 42 : 40);
    mpp_enc_cfg_set_s32(config, "h264:cabac_en", 1);
    mpp_enc_cfg_set_s32(config, "h264:cabac_idc", 0);
    mpp_enc_cfg_set_s32(config, "h264:trans8x8", 1);
    if (api_->control(context_, MPP_ENC_SET_CFG, config) != MPP_OK) {
        mpp_enc_cfg_deinit(config);
        error_ = "设置 MPP 编码配置失败";
        return;
    }
    mpp_enc_cfg_deinit(config);

    // 获取 H.264 SPS/PPS 头部数据，用于关键帧前插入。
    MppPacket header_packet = nullptr;
    if (mpp_packet_init_with_buffer(&header_packet, packet_buffer_) != MPP_OK) {
        error_ = "创建 H.264 SPS/PPS 缓冲失败";
        return;
    }

    // 设置输出包长度为 0，表示获取 SPS/PPS 数据。
    mpp_packet_set_length(header_packet, 0);
    if (api_->control(context_, MPP_ENC_GET_HDR_SYNC, header_packet) != MPP_OK) {
        mpp_packet_deinit(&header_packet);
        error_ = "获取 H.264 SPS/PPS 失败";
        return;
    }
    // SPS/PPS 数据已经写入 header_packet，获取其内容。
    const auto* position = static_cast<const uint8_t*>(mpp_packet_get_pos(header_packet));
    const size_t length = mpp_packet_get_length(header_packet);
    header_.assign(position, position + length);
    mpp_packet_deinit(&header_packet);
}

MppH264Encoder::~MppH264Encoder()
{
    if (context_) mpp_destroy(context_);
    if (packet_buffer_) mpp_buffer_put(packet_buffer_);
    if (frame_buffer_) mpp_buffer_put(frame_buffer_);
    if (group_) mpp_buffer_group_put(group_);
}

int MppH264Encoder::input_dma_fd() const
{
    return mpp_buffer_get_fd(frame_buffer_);
}

// 编码一帧 YUV420SP 数据，返回 H.264 编码数据。
std::vector<uint8_t> MppH264Encoder::encode(uint64_t timestamp_us, bool& keyframe)
{
    keyframe = false;
    if (context_ == nullptr || api_ == nullptr || !error_.empty()) {
        if (error_.empty()) error_ = "MPP 编码器未初始化";
        std::cerr << error_ << "\n";
        return {};
    }
    MppFrame frame = nullptr;
    if (mpp_frame_init(&frame) != MPP_OK) {
        error_ = "mpp_frame_init 失败";
        std::cerr << error_ << "\n";
        return {};
    }
    mpp_frame_set_width(frame, width_);
    mpp_frame_set_height(frame, height_);
    mpp_frame_set_hor_stride(frame, hor_stride_);
    mpp_frame_set_ver_stride(frame, ver_stride_);
    mpp_frame_set_fmt(frame, MPP_FMT_YUV420SP);
    mpp_frame_set_pts(frame, timestamp_us);
    mpp_frame_set_buffer(frame, frame_buffer_);

    // 将 MPP 输出包缓冲设置为 frame 的输出包，编码后输出数据将写入该缓冲。
    MppPacket output = nullptr;
    if (mpp_packet_init_with_buffer(&output, packet_buffer_) != MPP_OK) {
        mpp_frame_deinit(&frame);
        error_ = "创建 MPP 输出包失败";
        std::cerr << error_ << "\n";
        return {};
    }
    mpp_packet_set_length(output, 0);   // 设置输出包长度为 0，表示编码输出数据将写入该包。
    mpp_meta_set_packet(mpp_frame_get_meta(frame), KEY_OUTPUT_PACKET, output); // 将输出包设置到 frame 的元数据中，编码后输出数据将写入该包。
    MPP_RET result = api_->encode_put_frame(context_, frame); // 将 frame 送入编码器进行编码，编码后输出数据将写入 output。
    mpp_frame_deinit(&frame); // 编码完成后释放 frame，输出数据已经写入 output。
    if (result != MPP_OK) {
        mpp_packet_deinit(&output);
        error_ = "MPP encode_put_frame 失败";
        std::cerr << error_ << "\n";
        return {};
    }
    result = api_->encode_get_packet(context_, &output); // 从编码器获取输出包 output，输出数据已经写入该包。
    if (result != MPP_OK || !output) {
        if (output) mpp_packet_deinit(&output);
        error_ = "MPP encode_get_packet 失败";
        std::cerr << error_ << "\n";
        return {};
    }

    // 把 MPP 输出的 H.264 数据复制到一个独立的 std::vector 中
    const auto* position = static_cast<const uint8_t*>(mpp_packet_get_pos(output));
    const size_t length = mpp_packet_get_length(output);
    keyframe = contains_idr(position, length);
    std::vector<uint8_t> bytes;
    bytes.reserve(length + (keyframe ? header_.size() : 0));
    if (keyframe) bytes.insert(bytes.end(), header_.begin(), header_.end());
    bytes.insert(bytes.end(), position, position + length);
    mpp_packet_deinit(&output);
    return bytes;
}

// 检测 H.264 NALU 中是否包含 IDR 帧（NALU type=5）。
bool MppH264Encoder::contains_idr(const uint8_t* data, size_t length)
{
    for (size_t i = 0; i + 4 < length; ++i) {
        size_t nal = 0;
        if (data[i] == 0 && data[i + 1] == 0 && data[i + 2] == 1)
            nal = i + 3;
        else if (i + 4 < length && data[i] == 0 && data[i + 1] == 0 &&
                 data[i + 2] == 0 && data[i + 3] == 1)
            nal = i + 4;
        if (nal && nal < length && (data[nal] & 0x1f) == 5) return true;
    }
    return false;
}
