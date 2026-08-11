#include "RockchipCamera.hpp"
#include "camera_source.h"
#include "mpp_buffer.h"
#include "mpp_err.h"
#include "mpp_frame.h"
#include "mpp_packet.h"
#include "rga.h"
#include "rk_mpi.h"
#include "rk_type.h"
#include "rk_venc_cfg.h"
#include <cstddef>
#include <cstring>
#include <memory>
#include <rga/im2d_buffer.h>
#include <rga/im2d_single.h>
#include <rga/im2d_type.h>
#include <spdlog/spdlog.h>
#include <utility>
//rga相关
#include <rga/RgaApi.h>
#include <rga/im2d.h>
#include <rga/RgaUtils.h>

bool RockchipCamera::init(int width, int height, std::string cam_path,
                          int buffer_count, MppFrameFormat fmt, int fps) {
    MPP_RET ret = MPP_OK;
    CamSourcePtr cam_ptr = nullptr;
    CamSource *cam = nullptr;
    MppCtxPtr ctx_ptr = nullptr;
    MppCtx ctx_ = nullptr;
    cam = camera_source_init(cam_path.c_str(), buffer_count,
                            width, height, fmt, fps);
    if (cam == nullptr) {
        spdlog::error("camera_source_init error!");
        return false;
    }
    cam_ptr = std::shared_ptr<CamSource>(cam, [](CamSource* p) {
        camera_source_deinit(p);
    });

    //分配好内存
    ret = mpp_create(&ctx_, &mpi_);
    if (ret != MPP_OK) {
        spdlog::error("mpp_create error!");
        return false;
    }
    ctx_ptr.reset(ctx_);    

    //将ctx设置为编码器ctx 初始化硬件
    ret = mpp_init(ctx_, MPP_CTX_ENC, MPP_VIDEO_CodingAVC);
    if (ret != MPP_OK) {
        spdlog::error("mpp_init error!");
        return false;
    }  

    cam_ptr_ = std::move(cam_ptr);
    ctx_ptr_ = std::move(ctx_ptr);

    width_ = width;
    height_ = height;
    cam_path_ = cam_path;
    fmt_ = fmt;

    const int stride = ((width_ + 15) / 16) * 16;
    const int output_size = stride * height_ * 3 / 2;
    ret = mpp_buffer_group_get(&rga_buffer_group_, MPP_BUFFER_TYPE_ION,
                               MPP_BUFFER_INTERNAL, "rga", "encode");
    if (ret != MPP_OK) {
        spdlog::error("mpp_buffer_group_get error: {}", static_cast<int>(ret));
        return false;
    }
    ret = mpp_buffer_get(rga_buffer_group_, &rga_output_buffer_, output_size);
    if (ret != MPP_OK) {
        spdlog::error("mpp_buffer_get error: {}", static_cast<int>(ret));
        return false;
    }
    rga_output_handle_ = importbuffer_fd(mpp_buffer_get_fd(rga_output_buffer_),
                                         output_size);
    if (!rga_output_handle_) {
        spdlog::error("importbuffer_fd output failed");
        return false;
    }

    is_inited_ = true;

    return true;
}

bool RockchipCamera::config(std::function<void(MppEncCfg&)> config_callback) {
    if (is_inited_ == false) {
        spdlog::error("please init first!");
        return false;        
    }

    MPP_RET ret = MPP_OK;
    MppEncCfgPtr cfg_ptr = nullptr;
    MppEncCfg cfg = nullptr;

    ret = mpp_enc_cfg_init(&cfg);
    if (ret != MPP_OK) {
        spdlog::error("mpp_enc_cfg_init error!");
        return false;
    }      
    cfg_ptr.reset(cfg);

    config_callback(cfg);

    ret = mpi_->control(ctx_ptr_.get(), MPP_ENC_SET_CFG, cfg);
    if (ret != MPP_OK) {
        spdlog::error("MPP_ENC_SET_CFG error:{}!", static_cast<int>(ret));
        return false;
    }

    //因为是实时流获取 在此处设置内联模式：在此模式下 每个I帧前都会打包SPS/PPS
    MppEncHeaderMode header_mode = MPP_ENC_HEADER_MODE_EACH_IDR;
    ret = mpi_->control(ctx_ptr_.get(), MPP_ENC_SET_HEADER_MODE, &header_mode);
    if (ret != MPP_OK) {
        spdlog::error("MPP_ENC_SET_HEADER_MODE error!");
        return false;
    }   

    cfg_ptr_ = std::move(cfg_ptr);

    is_configed_ = true;

    return true;
}

std::unique_ptr<CameraFrame> RockchipCamera::capture(bool is_encode) {
    int cam_idx = camera_source_get_frame(cam_ptr_.get()); 
    if (cam_idx < 0) {
        spdlog::warn("V4L2 capture timeout or dequeue failure");
        return nullptr;
    }

    // 拿到原始数据的长度和地址
    size_t frame_len = cam_ptr_->fbuf[cam_idx].bytesused;
    if (!frame_len)
        frame_len = cam_ptr_->fbuf[cam_idx].length;
    void* frame_start = cam_ptr_->fbuf[cam_idx].start;

    // 1. 在堆上分配 CameraFrame 对象，同时内部 vector 分配 frame_len 空间
    auto cam_frame_ptr = std::make_unique<CameraFrame>(frame_len);
    
    // 2. 填充基础信息
    cam_frame_ptr->height = height_;
    cam_frame_ptr->width = width_;
    cam_frame_ptr->cam_idx = cam_idx;
    cam_frame_ptr->length = static_cast<int>(frame_len);
    cam_frame_ptr->cam_ptr = cam_ptr_;

    // 3. 内存拷贝：从驱动缓冲区拷贝到我们新申请的堆内存中
    // 注意：使用的是 memcpy，且目标地址是 data.data()
    if (!is_encode) {
        std::memcpy(cam_frame_ptr->data.data(), frame_start, frame_len);
    }

    spdlog::debug("capture success");
    return cam_frame_ptr;
}

std::unique_ptr<CameraPacket> RockchipCamera::encode(CameraFrame& frame){
    //进行单帧编码 生命周期由外部进行管理
    //函数内部的frame生命周期跟随函数 函数开始时分配 结束后释放或者归还

    MPP_RET ret = MPP_OK;
    

    //对缓冲区的图像进行格式转换 MPP似乎只支持NV12格式
    int input_size, output_size, input_fmt;
    input_fmt = RK_FORMAT_YUYV_422;  // 摄像头输出 YUYV

    // 计算stride（16字节对齐）
    int stride = ((frame.width + 15) / 16) * 16;

    // 计算输入输出大小（考虑stride）
    input_size = stride * frame.height * 2;  // YUYV: 2 bytes per pixel
    output_size = stride * frame.height * 3 / 2;  // NV12: 1.5 bytes per pixel

    //获取frame的dma_fd
    int rga_input_buf_fd = cam_ptr_->fbuf[frame.cam_idx].export_fd;
    spdlog::debug("input_fd={}, size={}x{}, stride={}", rga_input_buf_fd, frame.width, frame.height, stride);
    
    // 输出 DMA 缓冲区在初始化时分配，避免每帧申请/释放 ION 内存。
    int rga_output_buf_fd = mpp_buffer_get_fd(rga_output_buffer_);
    spdlog::debug("output_fd={}, output_size={}", rga_output_buf_fd, output_size);

    //进行rga相关封装
    rga_buffer_t input_img, output_img;
    memset(&input_img, 0, sizeof(input_img));
    memset(&output_img, 0, sizeof(output_img));

    rga_buffer_handle_t& input_handle = rga_input_handles_[frame.cam_idx];
    if (!input_handle)
        input_handle = importbuffer_fd(rga_input_buf_fd, input_size);
    if (input_handle == 0) {
        spdlog::error("importbuffer_fd input failed");
        return nullptr;
    }

    // 使用正确的stride进行buffer封装
    input_img = wrapbuffer_handle(input_handle, frame.width, frame.height, input_fmt);
    output_img = wrapbuffer_handle(rga_output_handle_, frame.width, frame.height,
                                   RK_FORMAT_YCbCr_420_SP);
    spdlog::debug("RGA: {}x{}, YUYV->NV12", frame.width, frame.height);

    int rga_ret = imcheck(input_img, output_img, {}, {});
    if (rga_ret < 0) {  // 只在负值时才认为是错误
        spdlog::error("imcheck failed: ret={}, msg={}", rga_ret, imStrError(static_cast<IM_STATUS>(rga_ret)));
        return nullptr;
    }
    //进行rga格式转换
    rga_ret = imcvtcolor(input_img, output_img, input_fmt, RK_FORMAT_YCbCr_420_SP);
    if (rga_ret < 0) {  // 只在负值时才认为是错误
        spdlog::error("imcvtcolor failed: ret={}, msg={}", rga_ret, imStrError(static_cast<IM_STATUS>(rga_ret)));
        return nullptr;
    }
    spdlog::debug("RGA convert success, ret={}", rga_ret);

    // 创建用于送入编码api的mpp_frame
    MppFrame mpp_frame;
    mpp_frame_init(&mpp_frame);
    mpp_frame_set_width(mpp_frame, frame.width);
    mpp_frame_set_height(mpp_frame, frame.height);
    mpp_frame_set_fmt(mpp_frame, MPP_FMT_YUV420SP);  // RGA 输出 NV12 格式
    mpp_frame_set_buffer(mpp_frame, rga_output_buffer_);
    mpp_frame_set_hor_stride(mpp_frame, stride); 
    mpp_frame_set_ver_stride(mpp_frame, frame.height);
    

    //送入编码器进行编码
    ret = mpi_->encode_put_frame(ctx_ptr_.get(), mpp_frame);
    if (ret != MPP_OK) {
        spdlog::error("encode_put_frame error: {}", static_cast<int>(ret));
        mpp_frame_deinit(&mpp_frame);
        return nullptr;
    }

    //获取编码结果
    MppPacket packet = nullptr;
    ret = mpi_->encode_get_packet(ctx_ptr_.get(), &packet);
    if (ret != MPP_OK) {
        spdlog::error("encode_get_packet error: {}", static_cast<int>(ret));
        mpp_frame_deinit(&mpp_frame);
        return nullptr;
    }

    //获取缓冲区信息
    void* start = mpp_packet_get_pos(packet);
    int length = static_cast<int>(mpp_packet_get_length(packet));
    signed long long int dts =  mpp_packet_get_dts(packet);
    spdlog::debug("Encoded packet: {} bytes", length);

    //拷贝缓冲区
    auto cam_packet_ptr = std::make_unique<CameraPacket>(length);
    if (length > 0) {
        memcpy(cam_packet_ptr->data.data(), start, length);
    }
    cam_packet_ptr->length = length;
    cam_packet_ptr->dts = dts;

    spdlog::debug("dts is: {}", dts);

    mpp_packet_deinit(&packet);
    mpp_frame_deinit(&mpp_frame);

    return cam_packet_ptr;
}

RockchipCamera::~RockchipCamera() {
    for (auto& handle : rga_input_handles_) {
        if (handle) {
            releasebuffer_handle(handle);
            handle = 0;
        }
    }
    if (rga_output_handle_) {
        releasebuffer_handle(rga_output_handle_);
        rga_output_handle_ = 0;
    }
    if (rga_output_buffer_) {
        mpp_buffer_put(rga_output_buffer_);
        rga_output_buffer_ = nullptr;
    }
    if (rga_buffer_group_) {
        mpp_buffer_group_put(rga_buffer_group_);
        rga_buffer_group_ = nullptr;
    }
}
