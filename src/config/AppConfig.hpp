#pragma once

#include <string>

#include "GB28181Client.hpp"
#include "StreamingServer.hpp"

struct OnvifConfig {
    int http_port = 8080;
    std::string username = "admin";
    std::string password = "admin123";
};

struct AppConfig {
    std::string device_ip = "192.168.137.2";
    OnvifConfig onvif;
    StreamingConfig streaming;
    GB28181Config gb28181;
    RecordingConfig recording;
};

class AppConfigLoader {
public:
    static bool load(const std::string &path, AppConfig &config,
                     std::string &error);
};
