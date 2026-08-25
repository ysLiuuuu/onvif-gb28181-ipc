#pragma once

/*
 * 工程统一运行参数。
 *
 * 这里使用 C/C++ 都能直接包含的常量变量，修改后重新编译即可生效。
 * C 版 ONVIF、C++ 主流程、媒体、GB28181 和录像模块共用这份配置。
 */

/* 设备和 ONVIF */
static const char CONFIG_DEVICE_IP[] = "192.168.137.2";
static const int CONFIG_ONVIF_HTTP_PORT = 8080;
static const char CONFIG_ONVIF_USERNAME[] = "admin";
static const char CONFIG_ONVIF_PASSWORD[] = "admin123";

/* V4L2 采集 */
static const char CONFIG_CAMERA_DEVICE[] = "/dev/video0";
static const int CONFIG_CAMERA_WIDTH = 640;
static const int CONFIG_CAMERA_HEIGHT = 480;
static const int CONFIG_CAMERA_FPS = 30;
static const int CONFIG_CAMERA_BUFFER_COUNT = 3;

/* H.264 编码 */
static const int CONFIG_ENCODER_BITRATE_TARGET = 4000000;
static const int CONFIG_ENCODER_BITRATE_MAX = 6000000;
static const int CONFIG_ENCODER_BITRATE_MIN = 1000000;
static const int CONFIG_ENCODER_GOP = 60;

/* RTSP / ZLMediaKit */
static const int CONFIG_RTSP_PORT = 8554;
static const char CONFIG_RTSP_APP[] = "live";
static const char CONFIG_RTSP_STREAM[] = "main";

/* GB28181 */
static const int CONFIG_GB28181_ENABLED = 1;
static const char CONFIG_GB28181_SERVER_IP[] = "192.168.137.25";
static const int CONFIG_GB28181_SERVER_PORT = 5060;
static const char CONFIG_GB28181_SERVER_ID[] = "34020000002000000001";
static const char CONFIG_GB28181_DOMAIN[] = "3402000000";
static const char CONFIG_GB28181_DEVICE_ID[] = "34020000001320000001";
static const char CONFIG_GB28181_CHANNEL_ID[] = "34020000001310000001";
static const char CONFIG_GB28181_DEVICE_NAME[] = "OrangePi Camera";
static const char CONFIG_GB28181_MANUFACTURER[] = "Orange Pi";
static const char CONFIG_GB28181_MODEL[] = "RK3588-IPC";
static const char CONFIG_GB28181_PASSWORD[] = "12345678";
static const int CONFIG_GB28181_LOCAL_PORT = 5060;
static const int CONFIG_GB28181_EXPIRES = 3600;
static const int CONFIG_GB28181_KEEPALIVE = 60;
static const char CONFIG_GB28181_TRANSPORT[] = "UDP";

/* 录像 */
static const int CONFIG_RECORDING_ENABLED = 0;
static const char CONFIG_RECORDING_OUTPUT_DIR[] = "/home/orangepi/recordings";
static const unsigned int CONFIG_RECORDING_SEGMENT_DURATION_SECONDS = 300;
static const unsigned int CONFIG_RECORDING_SEGMENT_SIZE_MB = 256;
static const unsigned int CONFIG_RECORDING_MAX_QUEUE_FRAMES = 120;

#ifdef __cplusplus

#include <stddef.h>
#include <stdint.h>
#include <string>

/* 分段录像配置。 */
struct RecordingConfig {
    bool enabled = CONFIG_RECORDING_ENABLED != 0;
    std::string output_dir = CONFIG_RECORDING_OUTPUT_DIR;
    uint32_t segment_duration_seconds = CONFIG_RECORDING_SEGMENT_DURATION_SECONDS;
    uint32_t segment_size_mb = CONFIG_RECORDING_SEGMENT_SIZE_MB;
    size_t max_queue_frames = CONFIG_RECORDING_MAX_QUEUE_FRAMES;
};

/* 采集、编码和 RTSP 推流配置。 */
struct StreamingConfig {
    std::string device_path = CONFIG_CAMERA_DEVICE;
    int width = CONFIG_CAMERA_WIDTH;
    int height = CONFIG_CAMERA_HEIGHT;
    int fps = CONFIG_CAMERA_FPS;
    int buffer_count = CONFIG_CAMERA_BUFFER_COUNT;
    int bps_target = CONFIG_ENCODER_BITRATE_TARGET;
    int bps_max = CONFIG_ENCODER_BITRATE_MAX;
    int bps_min = CONFIG_ENCODER_BITRATE_MIN;
    int gop = CONFIG_ENCODER_GOP;
    int rtsp_port = CONFIG_RTSP_PORT;
    std::string zlm_app = CONFIG_RTSP_APP;
    std::string zlm_stream = CONFIG_RTSP_STREAM;
    RecordingConfig recording;
};

/* GB28181 SIP 和媒体会话配置。 */
struct GB28181Config {
    bool enabled = CONFIG_GB28181_ENABLED != 0;
    std::string server_ip = CONFIG_GB28181_SERVER_IP;
    uint16_t server_port = CONFIG_GB28181_SERVER_PORT;
    std::string server_id = CONFIG_GB28181_SERVER_ID;
    std::string domain = CONFIG_GB28181_DOMAIN;
    std::string device_id = CONFIG_GB28181_DEVICE_ID;
    std::string channel_id = CONFIG_GB28181_CHANNEL_ID;
    std::string device_name = CONFIG_GB28181_DEVICE_NAME;
    std::string manufacturer = CONFIG_GB28181_MANUFACTURER;
    std::string model = CONFIG_GB28181_MODEL;
    std::string password = CONFIG_GB28181_PASSWORD;
    std::string local_ip = CONFIG_DEVICE_IP;
    uint16_t local_port = CONFIG_GB28181_LOCAL_PORT;
    int expires = CONFIG_GB28181_EXPIRES;
    int keepalive = CONFIG_GB28181_KEEPALIVE;
    std::string transport = CONFIG_GB28181_TRANSPORT;
};

#endif
