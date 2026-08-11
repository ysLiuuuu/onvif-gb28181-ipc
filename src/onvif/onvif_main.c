#include "soapH.h"
extern struct Namespace namespaces[];
#include <arpa/inet.h>
#include <unistd.h>
#include <sys/wait.h>
#include <stdio.h>
#include <string.h>
#include <signal.h>
#include <errno.h>
#include <stdbool.h>
#include "auth.h"

// 设备配置 - 可通过命令行参数修改
static char device_xaddrs[256] = "http://192.168.137.2:8080/onvif/device_service";
static int http_port = 8080;

// 导出给 discovery.c 使用
char* g_device_xaddrs = device_xaddrs;

// 认证凭据数据库（NULL = 不启用认证，在 main() 中初始化）
// 使用 auth_db_create() / auth_db_destroy() 管理。
// 子进程通过 fork 继承父进程内存映像，可安全读取此指针。
static onvif_user_db_t* g_auth_db = NULL;

// 全局退出标志（volatile 确保信号处理中的修改可见）
static volatile sig_atomic_t keep_running = 1;

// 信号处理函数
void signal_handler(int sig) {
    (void)sig; // 消除未使用参数警告
    keep_running = 0;
    printf("\nReceived shutdown signal, cleaning up...\n");
}

// SIGCHLD 处理：非阻塞地回收所有已结束的子进程，避免僵尸
static void sigchld_handler(int sig) {
    (void)sig;
    while (waitpid(-1, NULL, WNOHANG) > 0)
        ;
}

// 注册信号处理
void setup_signals() {
    struct sigaction sa;
    sa.sa_handler = signal_handler;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = SA_RESTART; // 重启被中断的系统调用

    sigaction(SIGINT, &sa, NULL);  // Ctrl+C
    sigaction(SIGTERM, &sa, NULL); // kill 命令
}

// 从 SOAP Action URI 中提取操作名（最后一个 '/' 后面的部分）
// 例: "http://www.onvif.org/ver10/device/wsdl/GetCapabilities" → "GetCapabilities"
static const char* op_name(const char* action) {
    if (!action)
        return "(unknown)";
    const char* p = strrchr(action, '/');
    return p ? p + 1 : action;
}

// gSOAP fheader 回调 — 每个 SOAP 请求头解析完毕后由 soap_serve_request() 调用。
// 当 g_auth_db 非 NULL 时强制 WS-UsernameToken 认证：
//   - check_auth() 返回 0  → 放行，继续处理请求
//   - check_auth() 返回 -1 → 缺少 wsse:Security 头
//   - check_auth() 返回 -2 → 用户名不存在
//   - check_auth() 返回 -3 → 密码错误
//   - check_auth() 返回 -4 → PasswordDigest Nonce 缺失
// 认证失败时返回 SOAP 错误，gSOAP 将向客户端回送 SOAP Fault。
static int onvif_check_auth_header(struct soap* soap) {
    const char* action = soap->action;
    if (!action && soap->header) {
        action = soap->header->wsa5__Action;
        if (!action)
            action = soap->header->wsa__Action;
    }

    const char* op = op_name(action);
    const char* host = soap->host[0] ? soap->host : "unknown";

    if (!g_auth_db) {
        fprintf(stderr, "[ONVIF] %-16s %-35s (auth disabled)\n", host, op);
        return SOAP_OK;
    }

    /* action 无法确定（客户端未发送 SOAPAction 头且无 WS-Addressing）：
     * fheader 时点 SOAP body 尚未解析，无法知道操作名。
     * 允许放行并在日志中标注，以兼容不发 SOAPAction 的客户端（如 ONVIF Test Tool）。*/
    if (!action) {
        fprintf(stderr, "[ONVIF] %-16s %-35s (no action — allowed)\n", host, op);
        return SOAP_OK;
    }

    /* 白名单操作：无需认证 */
    static const char* no_auth_ops[] = {/* ONVIF 规范强制 */
                                        "GetSystemDateAndTime",
                                        /* 设备发现类 — 客户端启动时枚举服务和能力 */
                                        "GetCapabilities", "GetServices", "GetServiceCapabilities",
                                        /* 设备信息展示类 — ODM 在登录前填充设备面板所需 */
                                        "GetScopes", "GetDeviceInformation", "GetDNS",
                                        "GetNetworkInterfaces", "GetHostname", "GetProfiles", NULL};
    if (action) {
        for (int i = 0; no_auth_ops[i]; i++) {
            if (strstr(action, no_auth_ops[i])) {
                fprintf(stderr, "[ONVIF] %-16s %-35s (public)\n", host, op);
                return SOAP_OK;
            }
        }
    }

    /* 需要认证的操作 */
    int rc = check_auth(soap, g_auth_db);
    switch (rc) {
    case 0:
        fprintf(stderr, "[ONVIF] %-16s %-35s OK\n", host, op);
        return SOAP_OK;
    case -1:
        fprintf(stderr, "[ONVIF] %-16s %-35s REJECTED (no wsse header)\n", host, op);
        return soap_send_fault_auth(soap);
    case -2:
        fprintf(stderr, "[ONVIF] %-16s %-35s REJECTED (unknown user)\n", host, op);
        return soap_send_fault_auth(soap);
    case -3:
        fprintf(stderr, "[ONVIF] %-16s %-35s REJECTED (wrong password)\n", host, op);
        return soap_send_fault_auth(soap);
    default:
        fprintf(stderr, "[ONVIF] %-16s %-35s REJECTED (rc=%d)\n", host, op, rc);
        return soap_send_fault_auth(soap);
    }
}

// HTTP 服务进程函数
void http_service_loop() {
    struct soap soap;
    soap_init2(&soap, SOAP_IO_KEEPALIVE, SOAP_IO_KEEPALIVE);
    soap_set_mode(&soap, SOAP_C_UTFSTRING);
    soap_set_namespaces(&soap, namespaces);
    // 支持服务停止后立即重启，避免旧连接的 TIME_WAIT 导致 8080 bind 失败。
    soap.bind_flags = SO_REUSEADDR;

    // 注册认证回调：每个请求解析完 SOAP 头后执行认证检查
    soap.fheader = onvif_check_auth_header;

    // accept_timeout 保持 1 秒，以便定期检查 keep_running 退出标志
    soap.accept_timeout = 1;
    // recv/send_timeout 设为 10 秒：由子进程独立持有，不阻塞父进程 accept，
    // 给 ONVIF 客户端足够的时间在 keep-alive 连接上发送后续请求。
    soap.recv_timeout = 10;
    soap.send_timeout = 10;

    // 注册 SIGCHLD：回收处理连接的子进程，避免僵尸
    struct sigaction sa_chld;
    sa_chld.sa_handler = sigchld_handler;
    sigemptyset(&sa_chld.sa_mask);
    sa_chld.sa_flags = SA_RESTART | SA_NOCLDSTOP;
    sigaction(SIGCHLD, &sa_chld, NULL);

    // 绑定 HTTP 端口
    if (!soap_valid_socket(soap_bind(&soap, NULL, http_port, 100))) {
        soap_print_fault(&soap, stderr);
        exit(1);
    }

    printf("ONVIF Device Service started on HTTP port %d...\n", http_port);
    printf("Press Ctrl+C to stop...\n");

    // HTTP 服务循环：accept → fork → 父进程立即继续 accept
    while (keep_running) {
        // 接受新连接
        int accept_result = soap_accept(&soap);
        if (accept_result < 0) {
            // 收到退出信号则结束循环
            if (!keep_running)
                break;
            // accept_timeout 到期且无连接时,gSOAP 返回 SOAP_TCP_ERROR(28)且
            // errnum==0;被信号中断则为 EINTR/EAGAIN/EWOULDBLOCK —— 这些都属正常,
            // 继续循环以周期性检查退出标志。只有 errnum 为真实 errno 时才算严重错误。
            if (soap.errnum == 0 || soap.errnum == EINTR || soap.errnum == EAGAIN ||
                soap.errnum == EWOULDBLOCK) {
                soap.error = SOAP_OK;
                continue;
            }
            fprintf(stderr, "HTTP accept error: %d (errno %d)\n", soap.error, soap.errnum);
            break;
        }

        // fork 子进程处理本次连接，父进程立刻回到 soap_accept，不阻塞新连接
        pid_t cpid = fork();
        if (cpid < 0) {
            perror("fork (per-connection) failed");
            // fork 失败时关闭客户端 socket，避免 fd 泄漏
            soap_closesock(&soap);
            soap_destroy(&soap);
            soap_end(&soap);
            continue;
        }

        if (cpid == 0) {
            // ── 子进程：处理该连接的 keep-alive 请求序列 ──
            // 关闭监听 socket 的子进程副本（只有父进程需要它）
            close(soap.master);
            soap.master = SOAP_INVALID_SOCKET;

            // soap_serve 内部已包含 keep-alive 循环（do...while(soap->keep_alive)），
            // 会在同一连接上连续处理多个请求，直到连接关闭或超时后才返回。
            // 只需调用一次，不能再套外层循环，否则连接结束后再次调用会在已关闭的
            // socket 上尝试解析 HTTP，导致 soap->tag="Envelope" →
            // "Method 'Envelope' not implemented" 错误。
            soap_serve(&soap);
            soap_destroy(&soap);
            soap_end(&soap);
            soap_done(&soap);
            exit(0);
        }

        // ── 父进程：关闭客户端 socket 的父进程副本，继续接受新连接 ──
        soap_closesock(&soap);
        soap_destroy(&soap);
        soap_end(&soap);
    }

    printf("\nShutting down HTTP service...\n");
    soap_done(&soap);
}

// UDP Discovery 服务函数
void udp_discovery_loop() {
    struct soap soap;
    struct ip_mreq mcast;

    soap_init2(&soap, SOAP_IO_UDP, SOAP_IO_UDP); //设置接收数据和发送数据都使用UDP协议
    soap_set_mode(&soap, SOAP_C_UTFSTRING); //收发都是XML 包含多种字符 使用UTF8编码处理
    soap_set_namespaces(&soap, namespaces); //生成/解析 XML 时使用命名空间前缀
    soap.bind_flags = SO_REUSEADDR;

    // 设置 1 秒超时，以便定期检查 keep_running 标志
    soap.recv_timeout = 1;
    soap.send_timeout = 1;

    if (!soap_valid_socket(
            soap_bind(&soap,
                      NULL, //可以调用设备的所有网卡进行通讯 如我的win主机上有10.xx的真实网卡接口
                            //也有192.xx的vmware网卡接口
                      3702, //应用port
                      10))) //链接队列的长度
    {
        soap_print_fault(&soap, stderr);
        exit(1);
    }

    /*
    在所有网卡上监听 来自239.255.255.250组 的多播数据
    向所有网卡中 239.255.255.250组的成员 发送数据
    */
    mcast.imr_multiaddr.s_addr = inet_addr("239.255.255.250");
    mcast.imr_interface.s_addr = htonl(INADDR_ANY);

    if (setsockopt(soap.master, IPPROTO_IP, IP_ADD_MEMBERSHIP, (char*)&mcast, sizeof(mcast)) < 0) {
        perror("setsockopt IP_ADD_MEMBERSHIP error");
        return;
    }

    printf("ONVIF Discovery Server started on UDP 3702...\n");
    printf("Press Ctrl+C to stop...\n");

    while (keep_running) {
        //接收UDP数据 解析SOAP/XML 反序列化为c结构体 调用__wsdd__Probe()
        if (soap_serve(&soap) != SOAP_OK) {
            // 检查是否为超时或信号中断（正常情况）
            if (soap.error == SOAP_EOF || soap.error == SOAP_EOM || !keep_running) {
                // 超时或退出信号，继续循环
                soap.error = SOAP_OK;
                continue;
            }
            // 其他严重错误才打印（忽略）
        }
        //会话级清理
        soap_destroy(&soap);
        soap_end(&soap);
    }

    printf("\nShutting down Discovery service...\n");
    //应用级清理
    soap_done(&soap);
}

/*
 * onvif_process_run() — ONVIF 协议进程入口。
 * 由 src/main.cpp fork 后在子进程中调用，负责：
 *   1. 再次 fork → 孙进程运行 HTTP 服务（port http_port）
 *                  → 自身运行 UDP WS-Discovery（port 3702）
 *   2. 信号处理、认证数据库初始化均在此进程内完成
 *
 * 参数：
 *   ip        — 设备 IP 地址字符串（例 "192.168.137.2"）
 *   port      — HTTP 服务端口（通常 8080）
 *   username  — ONVIF 认证用户名（NULL 表示禁用认证）
 *   password  — ONVIF 认证密码
 */
void onvif_process_run(const char* ip, int port, const char* username, const char* password) {
    /* 更新设备地址 */
    if (ip) {
        http_port = port;
        snprintf(device_xaddrs, sizeof(device_xaddrs), "http://%s:%d/onvif/device_service", ip,
                 port);
    }

    printf("----------------------------------------\n");
    printf("Device XAddrs: %s\n", device_xaddrs);
    printf("HTTP Port: %d\n", http_port);
    printf("----------------------------------------\n");

    /* 注册信号处理（各进程独立） */
    setup_signals();

    /* 初始化认证数据库 */
    if (username && password) {
        const char* creds[] = {username, password, NULL};
        g_auth_db = auth_db_create(creds);
        if (!g_auth_db) {
            fprintf(stderr, "[onvif] Failed to create auth database\n");
            exit(1);
        }
        printf("Authentication enabled (user: %s)\n", username);
    } else {
        printf("Authentication disabled\n");
    }
    printf("----------------------------------------\n");

    /* fork: 孙进程 = HTTP，自身 = UDP Discovery */
    pid_t pid = fork();
    if (pid < 0) {
        perror("fork (onvif http) failed");
        exit(1);
    } else if (pid == 0) {
        http_service_loop();
        exit(0);
    } else {
        udp_discovery_loop();
        printf("[onvif] Waiting for HTTP service to exit...\n");
        waitpid(pid, NULL, 0);
        printf("[onvif] ONVIF process stopped.\n");
    }
}
