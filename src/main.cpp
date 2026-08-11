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
 * 用法: ./onvif_server [app_config.json]
 */

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <csignal>
#include <unistd.h>
#include <sys/wait.h>

#include <spdlog/spdlog.h>

#include "streaming/StreamingServer.hpp"
#include "gb28181/GB28181Client.hpp"
#include "config/AppConfig.hpp"

/* onvif_process_run() 在纯 C 文件 src/onvif/onvif_main.c 中实现 */
extern "C" {
    void onvif_process_run(const char *ip, int port,
                           const char *username, const char *password);
    void onvif_set_media_config(int width, int height, int fps,
                                int bitrate_kbps, int gop, int rtsp_port,
                                const char *app, const char *stream);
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
int main(int argc, char *argv[])
{
    if (argc > 2) {
        std::fprintf(stderr, "Usage: %s [app_config.json]\n", argv[0]);
        return 2;
    }
    const std::string config_path = (argc == 2) ? argv[1] : "app_config.json";
    AppConfig config;
    std::string config_error;
    if (!AppConfigLoader::load(config_path, config, config_error)) {
        spdlog::error("Invalid configuration '{}': {}", config_path, config_error);
        return 2;
    }

    const char *ip = config.device_ip.c_str();
    onvif_set_media_config(config.streaming.width, config.streaming.height,
                           config.streaming.fps,
                           config.streaming.bps_target / 1000,
                           config.streaming.gop, config.streaming.rtsp_port,
                           config.streaming.zlm_app.c_str(),
                           config.streaming.zlm_stream.c_str());

    spdlog::info("Starting ONVIF Device Server");
    spdlog::info("  Device IP   : {}", ip);
    spdlog::info("  Config      : {}", config_path);
    spdlog::info("  HTTP port   : {}", config.onvif.http_port);
    spdlog::info("  RTSP port   : {}", config.streaming.rtsp_port);
    spdlog::info("  Auth user   : {}", config.onvif.username);

    /* ── fork: 子进程 = ONVIF，父进程 = streaming ─────── */
    pid_t pid = fork();
    if (pid < 0) {
        perror("fork failed");
        return 1;
    }

    if (pid == 0) {
        /* ── 子进程: ONVIF 协议（HTTP + UDP Discovery） ── */
        onvif_process_run(ip, config.onvif.http_port,
                          config.onvif.username.c_str(),
                          config.onvif.password.c_str());
        return 0;
    }

    /* ── 父进程: 摄像头采集 + RTSP 推流 ──────────────── */
    std::signal(SIGINT,  sig_handler);
    std::signal(SIGTERM, sig_handler);

    StreamingServer srv;
    if (!srv.start(ip, config.streaming)) {
        spdlog::error("Failed to start streaming server");
        kill(pid, SIGTERM);
        waitpid(pid, nullptr, 0);
        return 1;
    }

    if (!srv.start_recording(config.recording)) {
        spdlog::error("[recording] startup failed; streaming remains available");
    }

    GB28181Client gb;
    if (!gb.start(config.gb28181,
                  [&srv](const std::string &host, uint16_t port,
                         const std::string &ssrc, bool tcp) {
                      srv.start_gb28181_rtp(host, port, ssrc, tcp);
                  },
                  [&srv](const std::string &ssrc) {
                      srv.stop_gb28181_rtp(ssrc);
                  })) {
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
