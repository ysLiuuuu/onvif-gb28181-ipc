cmake_minimum_required(VERSION 3.10)

set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# Keep the public project version in one place. VERSION is intentionally a
# plain text file so release automation and Git tags can consume it directly.
set(PROJECT_VERSION "0.1.0")
if(EXISTS "${CMAKE_SOURCE_DIR}/VERSION")
    file(STRINGS "${CMAKE_SOURCE_DIR}/VERSION" PROJECT_VERSION LIMIT_COUNT 1)
    string(STRIP "${PROJECT_VERSION}" PROJECT_VERSION)
endif()

# =============================================================
# 项目设置 — C (gSOAP) + C++17 (camera/streaming)
# =============================================================
project(OnvifGB28181IPC VERSION ${PROJECT_VERSION} LANGUAGES C CXX)
set(CMAKE_C_STANDARD   99)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# =============================================================
# 1. SDK 路径 (交叉编译 sysroot 相关)
# =============================================================
# CMAKE_SYSROOT 由 cmake/arm64-toolchain.cmake 设置；
# 原生编译时使用系统默认路径。
if(CMAKE_SYSROOT)
    set(OPI_SYSROOT  "${CMAKE_SYSROOT}")
else()
    set(OPI_SYSROOT  "")
endif()

set(SDK_INC_PATH "${OPI_SYSROOT}/usr/include")
set(SDK_LIB_PATH "${OPI_SYSROOT}/usr/lib/aarch64-linux-gnu")

# MPP 源码树（含 osal/inc/mpp_mem.h 等内部头文件）
set(MPP_SOURCE_PATH "/home/lys/mpp-develop")

# ZLMediaKit（源码级 C++ 集成）
#   源码树：third_party/ZLMediaKit-src/   (build_zlm.sh 克隆)
#   库   ：third_party/zlmediakit/lib/     (build_zlm.sh 编译产物)
set(ZLM_SRC   "${CMAKE_SOURCE_DIR}/third_party/ZLMediaKit-src")
set(ZLM_BUILD "${CMAKE_SOURCE_DIR}/third_party/ZLMediaKit-build")
set(ZLM_RELEASE "${ZLM_SRC}/release/linux/Release")
set(SIP_PREFIX "${CMAKE_SOURCE_DIR}/third_party/sip-arm64")
set(FFMPEG_PREFIX "${CMAKE_SOURCE_DIR}/third_party/ffmpeg-arm64")

# =============================================================
# 2. 编译宏定义
# =============================================================
add_definitions(-DWITH_OPENSSL -DWITH_DOM)

# =============================================================
# 3. 查找系统依赖
# =============================================================
find_package(OpenSSL REQUIRED)
find_package(Threads REQUIRED)

# =============================================================
# 4. 第三方静态库：camera_source
# =============================================================
add_library(cam_source STATIC
    third_party/camera_source/camera_source.c
    third_party/camera_source/mpi_enc_utils.c
    third_party/camera_source/mpi_dec_utils.c
    third_party/camera_source/mpp_enc_roi_utils.c
    third_party/camera_source/mpp_opt.c
    third_party/camera_source/utils.c
    third_party/camera_source/dictionary.c
    third_party/camera_source/iniparser.c
)

target_include_directories(cam_source PUBLIC
    ${CMAKE_SOURCE_DIR}/third_party/camera_source
    ${SIP_PREFIX}/include
    ${MPP_SOURCE_PATH}/inc
    ${MPP_SOURCE_PATH}/osal/inc
    ${MPP_SOURCE_PATH}/mpp/inc             # mpp_internal.h
    ${MPP_SOURCE_PATH}/mpp/base/inc        # mpp_trie.h
    ${MPP_SOURCE_PATH}/utils               # mpp_enc_args.h
    ${MPP_SOURCE_PATH}/kmpp/base/inc       # kmpp_obj_func.h
    ${SDK_INC_PATH}/rockchip
    ${SDK_INC_PATH}
)

# =============================================================
# 5. 源文件列表
# =============================================================

# ── ONVIF 协议层 (C) ─────────────────────────────────────────
set(ONVIF_SOURCES
    src/onvif/onvif_main.c
    src/onvif/device_service.c
    src/onvif/discovery.c
    src/onvif/nsmap.c
    src/onvif/auth.c
    # gSOAP 生成代码（不手动编辑）
    gsoap/engine/stdsoap2.c
    gsoap/generated/soapC.c
    gsoap/generated/soapServer.c
    gsoap/generated/onvif_server_stubs.c
)

# ── 摄像头采集/编码层 (C++) ───────────────────────────────────
set(CAMERA_SOURCES
    src/camera/Camera.cpp
    src/camera/RockchipCamera.cpp
)

# ── ONVIF 媒体的 RTSP 推流层 (C++) — ZLMediaKit ─────────────
set(STREAMING_SOURCES
    src/streaming/ZLMStreamer.cpp
    src/streaming/StreamingServer.cpp
)

set(RECORDING_SOURCES
    src/recording/Mp4Recorder.cpp
)

add_library(mp4_recorder SHARED ${RECORDING_SOURCES})
target_include_directories(mp4_recorder PRIVATE
    ${CMAKE_SOURCE_DIR}/src/recording
    ${CMAKE_SOURCE_DIR}/third_party/spdlog
    ${FFMPEG_PREFIX}/include
)
target_compile_options(mp4_recorder PRIVATE -fvisibility=hidden)
target_link_libraries(mp4_recorder PRIVATE
    -Wl,--start-group
    ${FFMPEG_PREFIX}/lib/libavformat.a
    ${FFMPEG_PREFIX}/lib/libavcodec.a
    ${FFMPEG_PREFIX}/lib/libavutil.a
    -Wl,--end-group
    Threads::Threads m dl
)
target_link_options(mp4_recorder PRIVATE -Wl,--exclude-libs=ALL -Wl,-Bsymbolic)

add_executable(mp4_recorder_worker src/recording/Mp4RecorderWorker.cpp)
target_include_directories(mp4_recorder_worker PRIVATE ${CMAKE_SOURCE_DIR}/src/recording)
target_link_libraries(mp4_recorder_worker PRIVATE mp4_recorder)

set(GB28181_SOURCES
    src/gb28181/GB28181Client.cpp
)

set(RECORDING_PROXY_SOURCES
    src/recording/Mp4RecorderProxy.cpp
)

# =============================================================
# 6. 可执行目标
# =============================================================
add_executable(onvif_server
    src/main.cpp
    src/config/AppConfig.cpp
    ${ONVIF_SOURCES}
    ${CAMERA_SOURCES}
    ${STREAMING_SOURCES}
    ${RECORDING_PROXY_SOURCES}
    ${GB28181_SOURCES}
)
# ZLM's bundled jsoncpp archive was built as C++11. Compile only the loader
# without C++17 string_view overloads so its ABI matches that archive.
set_source_files_properties(src/config/AppConfig.cpp PROPERTIES
    COMPILE_OPTIONS "-std=gnu++14")

# =============================================================
# 7. 头文件路径
# =============================================================
target_include_directories(onvif_server PRIVATE
    # gSOAP / ONVIF
    ${CMAKE_SOURCE_DIR}/src/onvif
    ${CMAKE_SOURCE_DIR}/gsoap/generated
    ${CMAKE_SOURCE_DIR}/gsoap/engine
    ${CMAKE_SOURCE_DIR}/gsoap/plugins
    ${CMAKE_SOURCE_DIR}/gsoap/plugins/import
    # Camera / Streaming
    ${CMAKE_SOURCE_DIR}/src/camera
    ${CMAKE_SOURCE_DIR}/src/streaming
    ${CMAKE_SOURCE_DIR}/src/gb28181
    ${CMAKE_SOURCE_DIR}/src/recording
    ${CMAKE_SOURCE_DIR}/src/config
    # 第三方
    ${CMAKE_SOURCE_DIR}/third_party/spdlog          # spdlog/spdlog.h
    ${CMAKE_SOURCE_DIR}/third_party/camera_source
    ${SIP_PREFIX}/include
    ${FFMPEG_PREFIX}/include
    # MPP & RGA
    ${MPP_SOURCE_PATH}/inc
    ${MPP_SOURCE_PATH}/osal/inc
    ${SDK_INC_PATH}/rockchip
    ${SDK_INC_PATH}/rga
    ${SDK_INC_PATH}
    # ZLMediaKit C++ 头文件（源码树）
    ${ZLM_SRC}/src
    ${ZLM_SRC}/3rdpart/ZLToolKit/src
    ${ZLM_SRC}/3rdpart/jsoncpp/include
    ${ZLM_SRC}/3rdpart/media-server/libmpeg/include
    ${ZLM_SRC}/3rdpart
)

# =============================================================
# 8. 库搜索路径 & 链接
# =============================================================
target_link_directories(onvif_server PRIVATE
    ${SDK_LIB_PATH}
    ${ZLM_RELEASE}
    ${ZLM_BUILD}/3rdpart/ZLToolKit/lib
    ${SIP_PREFIX}/lib
    ${FFMPEG_PREFIX}/lib
)

target_link_libraries(onvif_server PRIVATE
    # gSOAP / ONVIF
    OpenSSL::SSL
    OpenSSL::Crypto
    # Camera
    rockchip_mpp
    rga
    cam_source
    # Streaming — ZLMediaKit C++ 库（层次②源码级集成）
    -Wl,--start-group
    ${ZLM_RELEASE}/libzlmediakit.a
    ${ZLM_RELEASE}/libext-codec.a
    ${ZLM_RELEASE}/libmpeg.a
    ${ZLM_RELEASE}/libjsoncpp.a
    ${ZLM_RELEASE}/libflv.a
    ${ZLM_RELEASE}/libmov.a
    -Wl,--end-group
    ZLToolKit
    # GB28181 SIP transaction/dialog stack
    ${SIP_PREFIX}/lib/libeXosip2.a
    ${SIP_PREFIX}/lib/libosip2.a
    ${SIP_PREFIX}/lib/libosipparser2.a
    resolv
    # 系统
    Threads::Threads
    m
    dl
)

# =============================================================
# 9. 输出目录
# =============================================================
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_SOURCE_DIR}/bin)

message(STATUS "Configured OnvifIPC ${PROJECT_VERSION} for ${CMAKE_SYSTEM_NAME} / ${CMAKE_SYSTEM_PROCESSOR}")
message(STATUS "  ONVIF sources    : ${CMAKE_SOURCE_DIR}/src/onvif/")
message(STATUS "  Camera sources   : ${CMAKE_SOURCE_DIR}/src/camera/")
message(STATUS "  Streaming sources: ${CMAKE_SOURCE_DIR}/src/streaming/")
message(STATUS "  ZLMediaKit       : ${ZLM_RELEASE}/libzlmediakit.a")
message(STATUS "  MPP source       : ${MPP_SOURCE_PATH}")
