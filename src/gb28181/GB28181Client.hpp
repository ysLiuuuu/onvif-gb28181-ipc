#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <string>
#include <thread>

#include "config/Config.h"

struct eXosip_t;
struct eXosip_event;
typedef struct eXosip_event eXosip_event_t;

class GB28181Client {
  public:
    using StartRtp = std::function<void(const std::string&, uint16_t, const std::string&, bool)>;
    using StopRtp = std::function<void(const std::string&)>;

    ~GB28181Client() {
        stop();
    }
    bool start(const GB28181Config& cfg, StartRtp start_rtp, StopRtp stop_rtp);
    void stop();
    bool registered() const {
        return registered_.load();
    }

  private:
    void run();
    bool send_register(int expires);
    bool send_xml(const std::string& body);
    void send_keepalive();
    void answer_message(int tid, int status);
    void handle_message(const eXosip_event_t& event);
    void handle_invite(const eXosip_event_t& event);
    void close_call();

    GB28181Config cfg_;
    StartRtp start_rtp_;
    StopRtp stop_rtp_;
    std::atomic<bool> running_{false};
    std::atomic<bool> registered_{false};
    std::thread thread_;
    eXosip_t* context_ = nullptr;
    int registration_id_ = 0;
    uint32_t keepalive_sn_ = 1;
    std::string active_ssrc_;
};
