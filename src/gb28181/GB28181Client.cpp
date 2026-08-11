#include "GB28181Client.hpp"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstring>
#include <fstream>
#include <map>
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

std::string xml(const std::string& body, const std::string& tag) {
    auto a = body.find("<" + tag + ">");
    auto b = body.find("</" + tag + ">");
    if (a == std::string::npos || b == std::string::npos || b < a)
        return {};
    a += tag.size() + 2;
    return trim(body.substr(a, b - a));
}

std::string message_body(const osip_message_t* message) {
    osip_body_t* body = nullptr;
    if (!message || osip_message_get_body(message, 0, &body) != 0 || !body || !body->body)
        return {};
    return std::string(body->body, body->length);
}

bool method_is(const osip_message_t* message, const char* method) {
    return message && message->sip_method && osip_strcasecmp(message->sip_method, method) == 0;
}
} // namespace

bool GB28181Client::load_config(const std::string& path, GB28181Config& cfg) {
    std::ifstream f(path);
    if (!f)
        return false;
    std::map<std::string, std::string> kv;
    std::string line;
    while (std::getline(f, line)) {
        line = trim(line);
        if (line.empty() || line[0] == '#' || line[0] == ';' || line[0] == '[')
            continue;
        auto p = line.find('=');
        if (p != std::string::npos)
            kv[lower(trim(line.substr(0, p)))] = trim(line.substr(p + 1));
    }
    auto set = [&](const char* k, std::string& v) {
        auto i = kv.find(k);
        if (i != kv.end())
            v = i->second;
    };
    set("server_ip", cfg.server_ip);
    set("server_id", cfg.server_id);
    set("domain", cfg.domain);
    set("device_id", cfg.device_id);
    set("channel_id", cfg.channel_id);
    set("device_name", cfg.device_name);
    set("manufacturer", cfg.manufacturer);
    set("model", cfg.model);
    set("password", cfg.password);
    set("local_ip", cfg.local_ip);
    set("transport", cfg.transport);
    if (kv.count("enabled"))
        cfg.enabled =
            lower(kv["enabled"]) == "true" || kv["enabled"] == "1" || lower(kv["enabled"]) == "yes";
    if (kv.count("server_port"))
        cfg.server_port = static_cast<uint16_t>(std::stoi(kv["server_port"]));
    if (kv.count("local_port"))
        cfg.local_port = static_cast<uint16_t>(std::stoi(kv["local_port"]));
    if (kv.count("expires"))
        cfg.expires = std::stoi(kv["expires"]);
    if (kv.count("keepalive"))
        cfg.keepalive = std::stoi(kv["keepalive"]);
    return true;
}

bool GB28181Client::start(const GB28181Config& cfg, StartRtp start_rtp, StopRtp stop_rtp) {
    if (running_)
        return true;
    cfg_ = cfg;
    start_rtp_ = std::move(start_rtp);
    stop_rtp_ = std::move(stop_rtp);
    if (!cfg_.enabled) {
        spdlog::info("[gb28181] disabled by configuration");
        return true;
    }

    context_ = eXosip_malloc();
    if (!context_ || eXosip_init(context_) != 0) {
        spdlog::error("[gb28181] eXosip initialization failed");
        if (context_)
            osip_free(context_);
        context_ = nullptr;
        return false;
    }

    const int protocol = lower(cfg_.transport) == "tcp" ? IPPROTO_TCP : IPPROTO_UDP;
    if (eXosip_listen_addr(context_, protocol, cfg_.local_ip.c_str(), cfg_.local_port, AF_INET,
                           0) != 0) {
        spdlog::error("[gb28181] cannot bind SIP {}:{}", cfg_.local_ip, cfg_.local_port);
        eXosip_quit(context_);
        osip_free(context_);
        context_ = nullptr;
        return false;
    }
    eXosip_set_user_agent(context_, "OrangePi-GB28181/2.0 eXosip2");
    if (eXosip_add_authentication_info(context_, cfg_.device_id.c_str(), cfg_.device_id.c_str(),
                                       cfg_.password.c_str(), nullptr, nullptr) != 0) {
        spdlog::error("[gb28181] cannot configure SIP digest credentials");
        eXosip_quit(context_);
        osip_free(context_);
        context_ = nullptr;
        return false;
    }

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
    std::ostringstream body;
    body << "<?xml version=\"1.0\"?>\r\n<Notify><CmdType>Keepalive</CmdType><SN>" << keepalive_sn_++
         << "</SN><DeviceID>" << cfg_.device_id << "</DeviceID><Status>OK</Status></Notify>";
    send_xml(body.str());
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
    const auto cmd = xml(body, "CmdType");
    const auto sn = xml(body, "SN");
    if (cmd.empty())
        return;

    std::ostringstream out;
    if (cmd == "Catalog") {
        out << "<?xml version=\"1.0\" encoding=\"GB2312\"?>\r\n"
               "<Response><CmdType>Catalog</CmdType><SN>"
            << sn << "</SN><DeviceID>" << cfg_.device_id
            << "</DeviceID><SumNum>1</SumNum><DeviceList Num=\"1\"><Item>"
               "<DeviceID>"
            << cfg_.channel_id << "</DeviceID><Name>" << cfg_.device_name << "</Name><Manufacturer>"
            << cfg_.manufacturer << "</Manufacturer><Model>" << cfg_.model
            << "</Model><Owner>Owner</Owner><CivilCode>" << cfg_.domain << "</CivilCode><Address>"
            << cfg_.local_ip
            << "</Address><Parental>0</Parental><SafetyWay>0</SafetyWay>"
               "<RegisterWay>1</RegisterWay><Secrecy>0</Secrecy><Status>ON</Status>"
               "</Item></DeviceList></Response>";
    } else if (cmd == "DeviceInfo" || cmd == "DeviceStatus") {
        out << "<?xml version=\"1.0\"?>\r\n<Response><CmdType>" << cmd << "</CmdType><SN>" << sn
            << "</SN><DeviceID>" << cfg_.device_id << "</DeviceID><Result>OK</Result>";
        if (cmd == "DeviceInfo")
            out << "<DeviceName>" << cfg_.device_name << "</DeviceName><Manufacturer>"
                << cfg_.manufacturer << "</Manufacturer><Model>" << cfg_.model
                << "</Model><Firmware>1.0.0</Firmware><Channel>1</Channel>";
        else
            out << "<Online>ONLINE</Online><Status>OK</Status><Encode>ON</Encode>"
                   "<Record>OFF</Record>";
        out << "</Response>";
    } else {
        spdlog::debug("[gb28181] unsupported MANSCDP command {}", cmd);
        return;
    }
    send_xml(out.str());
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
                if (!registered_.exchange(true)) {
                    spdlog::info("[gb28181] registration successful");
                    send_keepalive();
                    last_keepalive = std::chrono::steady_clock::now();
                }
                break;
            case EXOSIP_REGISTRATION_FAILURE:
                registered_ = false;
                spdlog::warn("[gb28181] registration failed: SIP {}",
                             event->response ? event->response->status_code : 0);
                break;
            case EXOSIP_MESSAGE_NEW:
                if (method_is(event->request, "MESSAGE"))
                    handle_message(*event);
                else
                    answer_message(event->tid, 200);
                break;
            case EXOSIP_CALL_INVITE:
                handle_invite(*event);
                break;
            case EXOSIP_CALL_CLOSED:
            case EXOSIP_CALL_CANCELLED:
            case EXOSIP_CALL_RELEASED:
                close_call();
                break;
            default:
                break;
            }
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
