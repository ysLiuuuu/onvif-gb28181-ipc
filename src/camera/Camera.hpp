#pragma once

#include <iostream>
#include <memory>
#include <string>
#include "spdlog/spdlog.h"

extern "C"{
    #include "rk_mpi.h"
    #include "camera_source.h"
}


enum MPP_FORMAT{
    RK_MPP = 0
};

//camera基类 用于支持后续的瑞芯微MPP和海思MPP
class Camera{
public:
    static std::unique_ptr<Camera> create(MPP_FORMAT format);

    virtual ~Camera() = default;  // 虚析构函数，使类成为多态类型


protected:
    Camera() = default;

    //公用的属性
    int width_ = 0;
    int height_ = 0;
    std::string cam_path_;

    //公用的状态记录标志
    bool is_inited_ = false;
    bool is_configed_ = false; 

};