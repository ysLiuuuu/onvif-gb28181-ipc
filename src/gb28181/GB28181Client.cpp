#include "GB28181Client.hpp"
#include "xml/GB28181Xml.hpp"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <sstream>

#include <arpa/inet.h>
#include <eXosip2/eXosip.h>
#include <netinet/in.h>
#include <osipparser2/osip_message.h>
#include <spdlog/spdlog.h>

namespace {
std::string trim(std::string s) {
    auto ws = [](unsigned char c) { return std::isspace(c); };
    s.erase(s.begin(), std::find_if_not(s.begin(), s.end(), ws));
    s.erase(std::find_if_not(s.rbegin(), s.rend(), ws).base(), s.end());
    return s;
}

std::string lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return std::tolower(c); });
    return s;
}

std::string message_body(const osip_message_t* message) {
    osip_body_t* body = nullptr;
    if (!message || osip_message_get_body(message, 0, &body) != 0 || !body || !body->body)
        return {};
    return std::string(body->body, body->length);
}

} // namespace

bool GB28181Client::start(const GB28181Config& cfg, StartRtp start_rtp, StopRtp stop_rtp) {
    if (running_)
        return true;

    // 读取配置
    cfg_ = cfg;
    start_rtp_ = std::move(start_rtp);
    stop_rtp_ = std::move(stop_rtp);
    if (!cfg_.enabled) {
        spdlog::info("[gb28181] disabled by configuration");
        return true;
    }

    // 初始化eXosip
    context_ = eXosip_malloc();
    if (!context_ || eXosip_init(context_) != 0) {
        spdlog::error("[gb28181] eXosip initialization failed");
        if (context_)
            osip_free(context_);
        context_ = nullptr;
        return false;
    }

    // 绑定本地 SIP 端口
    const int protocol = lower(cfg_.transport) == "tcp" ? IPPROTO_TCP : IPPROTO_UDP;
    if (eXosip_listen_addr(context_, protocol, cfg_.local_ip.c_str(), cfg_.local_port, AF_INET,
                           0) != 0) {
        spdlog::error("[gb28181] cannot bind SIP {}:{}", cfg_.local_ip, cfg_.local_port);
        eXosip_quit(context_);
        osip_free(context_);
        context_ = nullptr;
        return false;
    }

    // 配置设备 ID 和密码
    eXosip_set_user_agent(context_, "OrangePi-GB28181/2.0 eXosip2");
    if (eXosip_add_authentication_info(context_, cfg_.device_id.c_str(), cfg_.device_id.c_str(),
                                       cfg_.password.c_str(), nullptr, nullptr) != 0) {
        spdlog::error("[gb28181] cannot configure SIP digest credentials");
        eXosip_quit(context_);
        osip_free(context_);
        context_ = nullptr;
        return false;
    }

    // 启动线程
    running_ = true;
    thread_ = std::thread(&GB28181Client::run, this);
    spdlog::info("[gb28181] eXosip2 SIP {}:{} -> {}:{} device={}", cfg_.local_ip, cfg_.local_port,
                 cfg_.server_ip, cfg_.server_port, cfg_.device_id);
    return true;
}

void GB28181Client::stop() {
    if (!running_.exchange(false))
        return;
    if (thread_.joinable())
        thread_.join();
    if (!active_ssrc_.empty() && stop_rtp_)
        stop_rtp_(active_ssrc_);
    active_ssrc_.clear();
}

bool GB28181Client::send_register(int expires) {
    const std::string from = "sip:" + cfg_.device_id + "@" + cfg_.domain;
    const std::string proxy =
        "sip:" + cfg_.server_id + "@" + cfg_.server_ip + ":" + std::to_string(cfg_.server_port);
    const std::string contact =
        "sip:" + cfg_.device_id + "@" + cfg_.local_ip + ":" + std::to_string(cfg_.local_port);
    osip_message_t* request = nullptr;
    eXosip_lock(context_);
    if (registration_id_ < 1) {
        registration_id_ = eXosip_register_build_initial_register(
            context_, from.c_str(), proxy.c_str(), contact.c_str(), expires, &request);
    } else {
        eXosip_register_build_register(context_, registration_id_, expires, &request);
    }
    const int result = request && registration_id_ > 0
                           ? eXosip_register_send_register(context_, registration_id_, request)
                           : -1;
    eXosip_unlock(context_);
    if (result != 0)
        spdlog::error("[gb28181] REGISTER send failed: {}", result);
    return result == 0;
}

bool GB28181Client::send_xml(const std::string& body) {
    const std::string to =
        "sip:" + cfg_.server_id + "@" + cfg_.server_ip + ":" + std::to_string(cfg_.server_port);
    const std::string from = "sip:" + cfg_.device_id + "@" + cfg_.domain;
    osip_message_t* request = nullptr;
    eXosip_lock(context_);
    int result = eXosip_message_build_request(context_, &request, "MESSAGE", to.c_str(),
                                              from.c_str(), nullptr);
    if (result == 0 && request) {
        osip_message_set_content_type(request, "Application/MANSCDP+xml");
        osip_message_set_body(request, body.data(), body.size());
        result = eXosip_message_send_request(context_, request);
    }
    eXosip_unlock(context_);
    if (result < 0)
        spdlog::warn("[gb28181] MESSAGE send failed: {}", result);
    return result >= 0;
}

void GB28181Client::send_keepalive() {
    send_xml(gb28181::xml::make_keepalive(keepalive_sn_++, cfg_));
}

void GB28181Client::answer_message(int tid, int status) {
    osip_message_t* answer = nullptr;
    eXosip_lock(context_);
    const int built = eXosip_message_build_answer(context_, tid, status, &answer);
    const int sent = built == 0 ? eXosip_message_send_answer(context_, tid, status, answer) : built;
    eXosip_unlock(context_);
    if (sent != 0)
        spdlog::warn("[gb28181] SIP response {} failed: {}", status, sent);
}

void GB28181Client::handle_message(const eXosip_event_t& event) {
    answer_message(event.tid, 200);
    const auto body = message_body(event.request);
    std::string cmd;
    std::string sn;
    if (!gb28181::xml::parse_command(body, cmd, sn)) {
        spdlog::warn("[gb28181] invalid MANSCDP XML");
        return;
    }

    if (cmd == "Catalog") {
        send_xml(gb28181::xml::make_catalog(sn, cfg_));
    } else if (cmd == "DeviceInfo" || cmd == "DeviceStatus") {
        if (cmd == "DeviceInfo") {
            send_xml(gb28181::xml::make_device_info(sn, cfg_));
        } else {
            send_xml(gb28181::xml::make_device_status(sn, cfg_));
        }
    } else {
        spdlog::debug("[gb28181] unsupported MANSCDP command {}", cmd);
        return;
    }
}

void GB28181Client::handle_invite(const eXosip_event_t& event) {
    const auto body = message_body(event.request);
    std::istringstream input(body);
    std::string line, remote_ip, ssrc;
    uint16_t remote_port = 0;
    bool tcp = false;
    while (std::getline(input, line)) {
        line = trim(line);
        if (line.rfind("c=IN IP4 ", 0) == 0)
            remote_ip = trim(line.substr(9));
        else if (line.rfind("m=video ", 0) == 0) {
            std::istringstream media(line.substr(8));
            std::string protocol;
            media >> remote_port >> protocol;
            tcp = lower(protocol).find("tcp") != std::string::npos;
        } else if (line.rfind("y=", 0) == 0)
            ssrc = trim(line.substr(2));
    }

    if (remote_ip.empty() || remote_port == 0) {
        osip_message_t* answer = nullptr;
        eXosip_lock(context_);
        if (eXosip_call_build_answer(context_, event.tid, 400, &answer) == 0)
            eXosip_call_send_answer(context_, event.tid, 400, answer);
        eXosip_unlock(context_);
        return;
    }
    if (ssrc.empty())
        ssrc = "0" + cfg_.channel_id.substr(cfg_.channel_id.size() - 9);

    std::ostringstream sdp;
    sdp << "v=0\r\no=" << cfg_.device_id << " 0 0 IN IP4 " << cfg_.local_ip
        << "\r\ns=Play\r\nc=IN IP4 " << cfg_.local_ip << "\r\nt=0 0\r\nm=video " << remote_port
        << " " << (tcp ? "TCP/RTP/AVP" : "RTP/AVP")
        << " 96\r\na=sendonly\r\na=rtpmap:96 PS/90000\r\n"
        << (tcp ? "a=setup:active\r\na=connection:new\r\n" : "") << "y=" << ssrc
        << "\r\nf=v/2/4/25/1/0a/0/0/0\r\n";

    osip_message_t* answer = nullptr;
    eXosip_lock(context_);
    int result = eXosip_call_build_answer(context_, event.tid, 200, &answer);
    if (result == 0 && answer) {
        osip_message_set_content_type(answer, "application/sdp");
        const auto payload = sdp.str();
        osip_message_set_body(answer, payload.data(), payload.size());
        result = eXosip_call_send_answer(context_, event.tid, 200, answer);
    }
    eXosip_unlock(context_);
    if (result != 0) {
        spdlog::error("[gb28181] INVITE answer failed: {}", result);
        return;
    }

    if (active_ssrc_ != ssrc) {
        if (!active_ssrc_.empty() && stop_rtp_)
            stop_rtp_(active_ssrc_);
        active_ssrc_ = ssrc;
        if (start_rtp_)
            start_rtp_(remote_ip, remote_port, ssrc, tcp);
    }
    spdlog::info("[gb28181] INVITE {}:{} ssrc={} {}", remote_ip, remote_port, ssrc,
                 tcp ? "TCP" : "UDP");
}

void GB28181Client::close_call() {
    if (!active_ssrc_.empty() && stop_rtp_)
        stop_rtp_(active_ssrc_);
    if (!active_ssrc_.empty())
        spdlog::info("[gb28181] call closed ssrc={}", active_ssrc_);
    active_ssrc_.clear();
}

void GB28181Client::run() {
    // 发送注册请求 远端ip port id都已经再config里面了 初始化的时候就传入了
    if (!send_register(cfg_.expires)) {
        running_ = false;
    }
    auto last_keepalive = std::chrono::steady_clock::now();
    while (running_) {
        eXosip_event_t* event = eXosip_event_wait(context_, 0, 200);
        eXosip_lock(context_);
        eXosip_automatic_action(context_);
        eXosip_unlock(context_);

        if (event) {
            switch (event->type) {
            case EXOSIP_REGISTRATION_SUCCESS:
                // 平台返回 REGISTER 成功，标记已注册并立即发送一次 Keepalive。
                if (!registered_.exchange(true)) {
                    spdlog::info("[gb28181] registration successful");
                    send_keepalive();
                    last_keepalive = std::chrono::steady_clock::now();
                }
                break;
            case EXOSIP_REGISTRATION_FAILURE:
                // REGISTER 失败，清除注册状态并记录平台返回的 SIP 状态码。
                registered_ = false;
                spdlog::warn("[gb28181] registration failed: SIP {}",
                             event->response ? event->response->status_code : 0);
                break;
            case EXOSIP_MESSAGE_NEW:
                // 平台下发 Catalog、DeviceInfo、DeviceStatus 等 MANSCDP XML 命令。
                handle_message(*event);
                break;
            case EXOSIP_CALL_INVITE:
                // 平台请求开始推流，由 handle_invite() 应答并通知 ZLMediaKit 输出 RTP。
                handle_invite(*event);
                break;
            case EXOSIP_CALL_CLOSED:
            case EXOSIP_CALL_CANCELLED:
            case EXOSIP_CALL_RELEASED:
                // 平台结束或取消会话，停止当前 SSRC 对应的 RTP 输出。
                close_call();
                break;
            default:
                break;
            }
            // eXosip2 事件使用完成后必须释放。
            eXosip_event_free(event);
        }

        const auto now = std::chrono::steady_clock::now();
        if (registered_ &&
            std::chrono::duration_cast<std::chrono::seconds>(now - last_keepalive).count() >=
                cfg_.keepalive) {
            send_keepalive();
            last_keepalive = now;
        }
    }

    if (registration_id_ > 0)
        send_register(0);
    registered_ = false;
    eXosip_quit(context_);
    osip_free(context_);
    context_ = nullptr;
    registration_id_ = 0;
}
