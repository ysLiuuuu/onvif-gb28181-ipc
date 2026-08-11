#pragma once

#include "Camera.hpp"
#include "camera_source.h"
#include "mpp_buffer.h"
#include "rk_mpi.h"
#include "rk_type.h"
#include "rk_venc_cfg.h"
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

// rga相关
#include <rga/RgaApi.h>
#include <rga/im2d.h>
#include <rga/RgaUtils.h>

//使用智能指针进行内存管理
// pointer指定什么 智能指针析构时就传给Deleter什么 但是必须要是指针类型
//此处因为MppCtx本质就是一个指针类型
struct MppCtxDeleter {
    using pointer = MppCtx; //决定get的返回类型 决定reset传入的类型
    void operator()(pointer p) {
        mpp_destroy(p);
    }
};

struct CamSourceDeleter {
    using pointer = CamSource*;
    void operator()(pointer p) {
        camera_source_deinit(p);
    }
};

struct MppEncCfgDeleter {
    using pointer = MppEncCfg;
    void operator()(pointer p) {
        mpp_enc_cfg_deinit(p);
    }
};

struct MppBufferGroupDeleter {
    using pointer = MppBufferGroup;
    void operator()(pointer p) {
        mpp_buffer_group_put(p);
    }
};

struct MppBufferDeleter {
    using pointer = MppBuffer;
    void operator()(pointer p) {
        mpp_buffer_put(p);
    }
};

struct RgaBufferHandleDeleter {
    using pointer = rga_buffer_handle_t*;
    void operator()(pointer p) {
        releasebuffer_handle(*p);
    }
};

using MppCtxPtr = std::unique_ptr<MppCtx, MppCtxDeleter>;
using CamSourcePtr = std::shared_ptr<CamSource>;
using MppEncCfgPtr = std::unique_ptr<MppEncCfg, MppEncCfgDeleter>;
using MppBufferGroupPtr = std::unique_ptr<MppBufferGroup, MppBufferGroupDeleter>;
using MppBufferPtr = std::unique_ptr<MppBuffer, MppBufferDeleter>;
using RgaBufferHandlePtr = std::unique_ptr<rga_buffer_handle_t, RgaBufferHandleDeleter>;

struct CameraFrame {
    std::vector<uint8_t> data;
    int width;
    int height;
    int cam_idx;
    int length;

    CamSourcePtr cam_ptr;

    CameraFrame(int len)
        : data(len), width(0), height(0), cam_idx(-1), length(0), cam_ptr(nullptr) {}
    ~CameraFrame() {
        camera_source_put_frame(cam_ptr.get(), cam_idx);
    }
};

struct CameraPacket {
    std::vector<uint8_t> data;
    int length;
    signed long long int dts;
    CameraPacket(int len) : data(len), length(0) {}
};

class RockchipCamera : public Camera {
  public:
    bool init(int width, int height, std::string cam_path, int buffer_count, MppFrameFormat fmt,
              int fps);
    bool config(std::function<void(MppEncCfg&)> config_callback);
    std::unique_ptr<CameraFrame> capture(bool is_encode = false);
    std::unique_ptr<CameraPacket> encode(CameraFrame& frame);

    //后续还需增加一些设置摄像头参数的API

    ~RockchipCamera();

  private:
    MppCtxPtr ctx_ptr_ = nullptr;
    MppApi* mpi_;
    CamSourcePtr cam_ptr_ = nullptr;
    MppEncCfgPtr cfg_ptr_ = nullptr;
    MppFrameFormat fmt_;
    MppBufferGroup rga_buffer_group_ = nullptr;
    MppBuffer rga_output_buffer_ = nullptr;
    rga_buffer_handle_t rga_output_handle_ = 0;
    rga_buffer_handle_t rga_input_handles_[10] = {};
};
