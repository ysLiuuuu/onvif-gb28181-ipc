#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <string>
#include <thread>

struct eXosip_t;
struct eXosip_event;
typedef struct eXosip_event eXosip_event_t;

struct GB28181Config {
    bool enabled = false;
    std::string server_ip = "192.168.137.25";
    uint16_t server_port = 5060;
    std::string server_id = "34020000002000000001";
    std::string domain = "3402000000";
    std::string device_id = "34020000001320000001";
    std::string channel_id = "34020000001310000001";
    std::string device_name = "OrangePi Camera";
    std::string manufacturer = "Orange Pi";
    std::string model = "RK3588-IPC";
    std::string password = "12345678";
    std::string local_ip = "192.168.137.2";
    uint16_t local_port = 5060;
    int expires = 3600;
    int keepalive = 60;
    std::string transport = "UDP";
};

class GB28181Client {
  public:
    using StartRtp = std::function<void(const std::string&, uint16_t, const std::string&, bool)>;
    using StopRtp = std::function<void(const std::string&)>;

    ~GB28181Client() {
        stop();
    }
    static bool load_config(const std::string& path, GB28181Config& cfg);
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
