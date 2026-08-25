/* src/main.cpp
 * 统一入口 — ONVIF 设备服务器 + 摄像头采集/编码 + RTSP 推流。
 *
 * 进程架构：
 *
 *   main() [C++]
 *     ├── fork()
 *     │   ├── 子进程 → onvif_process_run()   [纯 C, 现有逻辑]
 *     │   │   ├── fork()
 *     │   │   │   ├── 孙进程: HTTP ONVIF service (port 8080)
 *     │   │   │   └── 子进程: UDP WS-Discovery  (port 3702)
 *     │   └── 父进程 → StreamingServer         [C++]
 *     │       ├── std::thread: camera 采集+编码 → ZLMediaKit
 *     │       └── ZLMediaKit 内部线程: RTSP server (port 8554)
 *     └── waitpid / signal handling
 *
 * 用法: ./onvif_server
 */

#include <cstdio>
#include <csignal>
#include <unistd.h>
#include <sys/wait.h>

#include <spdlog/spdlog.h>

#include "streaming/StreamingServer.hpp"
#include "gb28181/GB28181Client.hpp"
#include "config/Config.h"

/* onvif_process_run() 在纯 C 文件 src/onvif/onvif_main.c 中实现 */
extern "C" {
void onvif_process_run(const char* ip, int port, const char* username, const char* password);
}

/* =========================================================================
 * 全局信号标志（父进程 streaming 使用）
 * ========================================================================= */
static volatile sig_atomic_t g_stop = 0;

static void sig_handler(int /*sig*/) {
    g_stop = 1;
}

/* =========================================================================
 * main
 * ========================================================================= */
int main() {
    StreamingConfig streaming_config;
    RecordingConfig recording_config;
    GB28181Config gb28181_config;

    spdlog::info("Starting ONVIF Device Server");
    spdlog::info("  Device IP   : {}", CONFIG_DEVICE_IP);
    spdlog::info("  HTTP port   : {}", CONFIG_ONVIF_HTTP_PORT);
    spdlog::info("  RTSP port   : {}", streaming_config.rtsp_port);
    spdlog::info("  Auth user   : {}", CONFIG_ONVIF_USERNAME);

    /* ── fork: 子进程 = ONVIF，父进程 = streaming ─────── */
    pid_t pid = fork();
    if (pid < 0) {
        perror("fork failed");
        return 1;
    }

    if (pid == 0) {
        /* ── 子进程: ONVIF 协议（HTTP + UDP Discovery） ── */
        //启动 ONVIF 服务,阻塞运行直到收到 SIGTERM 信号
        onvif_process_run(CONFIG_DEVICE_IP, CONFIG_ONVIF_HTTP_PORT, CONFIG_ONVIF_USERNAME,
                          CONFIG_ONVIF_PASSWORD);
        return 0;
    }

    /* ── 父进程: 摄像头采集 + RTSP 推流 ──────────────── */
    std::signal(SIGINT, sig_handler);
    std::signal(SIGTERM, sig_handler);

    // 初始化 ZLMediaKit 流媒体环境
    StreamingServer srv;
    if (!srv.start(CONFIG_DEVICE_IP, streaming_config)) {
        spdlog::error("Failed to start streaming server");
        kill(pid, SIGTERM);
        waitpid(pid, nullptr, 0);
        return 1;
    }

    // 启动录像功能
    if (!srv.start_recording(recording_config)) {
        spdlog::error("[recording] startup failed; streaming remains available");
    }

    // 启动 GB28181 客户端
    GB28181Client gb;
    if (!gb.start(
            gb28181_config,
            [&srv](const std::string& host, uint16_t port, const std::string& ssrc, bool tcp) {
                srv.start_gb28181_rtp(host, port, ssrc, tcp);
            },
            [&srv](const std::string& ssrc) { srv.stop_gb28181_rtp(ssrc); })) {
        spdlog::error("[gb28181] startup failed; ONVIF/RTSP remain available");
    }

    /* 等待信号（Ctrl+C 或 SIGTERM）*/
    while (!g_stop) {
        pause();
    }

    spdlog::info("Shutting down...");
    gb.stop();
    srv.stop();

    /* 通知 ONVIF 子进程退出并等待 */
    kill(pid, SIGTERM);
    waitpid(pid, nullptr, 0);

    spdlog::info("Stopped.");
    return 0;
}
