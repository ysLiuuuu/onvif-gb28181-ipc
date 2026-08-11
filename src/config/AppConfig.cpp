#include "AppConfig.hpp"

#include <arpa/inet.h>
#include <fstream>
#include <limits>
#include <sstream>

#include <json/json.h>

namespace {

bool object(const Json::Value& parent, const char* name, const Json::Value*& value,
            std::string& error) {
    const Json::String json_name(name);
    if (!parent.isMember(json_name) || !parent[json_name].isObject()) {
        error = std::string("missing or invalid object: ") + name;
        return false;
    }
    value = &parent[json_name];
    return true;
}

bool string_value(const Json::Value& obj, const char* key, std::string& out, std::string& error,
                  bool required = true) {
    const Json::String json_key(key);
    if (!obj.isMember(json_key)) {
        if (!required)
            return true;
        error = std::string("missing string: ") + key;
        return false;
    }
    if (!obj[json_key].isString() || obj[json_key].asString().empty()) {
        error = std::string("invalid string: ") + key;
        return false;
    }
    out = obj[json_key].asString();
    return true;
}

bool bool_value(const Json::Value& obj, const char* key, bool& out, std::string& error) {
    const Json::String json_key(key);
    if (!obj.isMember(json_key) || !obj[json_key].isBool()) {
        error = std::string("missing or invalid boolean: ") + key;
        return false;
    }
    out = obj[json_key].asBool();
    return true;
}

template <typename T>
bool uint_value(const Json::Value& obj, const char* key, T& out, uint64_t min, uint64_t max,
                std::string& error) {
    const Json::String json_key(key);
    if (!obj.isMember(json_key) || !obj[json_key].isUInt64()) {
        error = std::string("missing or invalid unsigned integer: ") + key;
        return false;
    }
    const uint64_t value = obj[json_key].asUInt64();
    if (value < min || value > max ||
        value > static_cast<uint64_t>(std::numeric_limits<T>::max())) {
        std::ostringstream os;
        os << "value out of range: " << key << " (" << min << ".." << max << ")";
        error = os.str();
        return false;
    }
    out = static_cast<T>(value);
    return true;
}

bool valid_ip(const std::string& ip) {
    struct in_addr address {};
    return inet_pton(AF_INET, ip.c_str(), &address) == 1;
}

} // namespace

bool AppConfigLoader::load(const std::string& path, AppConfig& cfg, std::string& error) {
    std::ifstream input(path);
    if (!input) {
        error = "cannot open configuration file: " + path;
        return false;
    }

    Json::Value root;
    Json::CharReaderBuilder builder;
    builder["collectComments"] = false;
    if (!Json::parseFromStream(builder, input, &root, &error) || !root.isObject()) {
        if (error.empty())
            error = "configuration root must be an object";
        return false;
    }

    const Json::Value *device, *onvif, *camera, *encoder, *streaming, *gb, *recording;
    if (!object(root, "device", device, error) || !object(root, "onvif", onvif, error) ||
        !object(root, "camera", camera, error) || !object(root, "encoder", encoder, error) ||
        !object(root, "streaming", streaming, error) || !object(root, "gb28181", gb, error) ||
        !object(root, "recording", recording, error))
        return false;

    if (!string_value(*device, "ip", cfg.device_ip, error) ||
        !uint_value(*onvif, "http_port", cfg.onvif.http_port, 1, 65535, error) ||
        !string_value(*onvif, "username", cfg.onvif.username, error) ||
        !string_value(*onvif, "password", cfg.onvif.password, error) ||
        !string_value(*camera, "device", cfg.streaming.device_path, error) ||
        !uint_value(*camera, "width", cfg.streaming.width, 16, 8192, error) ||
        !uint_value(*camera, "height", cfg.streaming.height, 16, 8192, error) ||
        !uint_value(*camera, "fps", cfg.streaming.fps, 1, 120, error) ||
        !uint_value(*camera, "buffer_count", cfg.streaming.buffer_count, 2, 32, error) ||
        !uint_value(*encoder, "bitrate_target", cfg.streaming.bps_target, 10000, 100000000,
                    error) ||
        !uint_value(*encoder, "bitrate_min", cfg.streaming.bps_min, 10000, 100000000, error) ||
        !uint_value(*encoder, "bitrate_max", cfg.streaming.bps_max, 10000, 100000000, error) ||
        !uint_value(*encoder, "gop", cfg.streaming.gop, 1, 1000, error) ||
        !uint_value(*streaming, "rtsp_port", cfg.streaming.rtsp_port, 1, 65535, error) ||
        !string_value(*streaming, "app", cfg.streaming.zlm_app, error) ||
        !string_value(*streaming, "stream", cfg.streaming.zlm_stream, error))
        return false;

    if (!valid_ip(cfg.device_ip)) {
        error = "invalid device.ip IPv4 address";
        return false;
    }
    if (!(cfg.streaming.bps_min <= cfg.streaming.bps_target &&
          cfg.streaming.bps_target <= cfg.streaming.bps_max)) {
        error = "encoder bitrate must satisfy min <= target <= max";
        return false;
    }

    if (!bool_value(*gb, "enabled", cfg.gb28181.enabled, error) ||
        !string_value(*gb, "server_ip", cfg.gb28181.server_ip, error) ||
        !uint_value(*gb, "server_port", cfg.gb28181.server_port, 1, 65535, error) ||
        !string_value(*gb, "server_id", cfg.gb28181.server_id, error) ||
        !string_value(*gb, "domain", cfg.gb28181.domain, error) ||
        !string_value(*gb, "device_id", cfg.gb28181.device_id, error) ||
        !string_value(*gb, "channel_id", cfg.gb28181.channel_id, error) ||
        !string_value(*gb, "device_name", cfg.gb28181.device_name, error) ||
        !string_value(*gb, "manufacturer", cfg.gb28181.manufacturer, error) ||
        !string_value(*gb, "model", cfg.gb28181.model, error) ||
        !string_value(*gb, "password", cfg.gb28181.password, error) ||
        !uint_value(*gb, "local_port", cfg.gb28181.local_port, 1, 65535, error) ||
        !uint_value(*gb, "expires", cfg.gb28181.expires, 60, 86400, error) ||
        !uint_value(*gb, "keepalive", cfg.gb28181.keepalive, 5, 3600, error) ||
        !string_value(*gb, "transport", cfg.gb28181.transport, error))
        return false;
    cfg.gb28181.local_ip = cfg.device_ip;
    if (!valid_ip(cfg.gb28181.server_ip)) {
        error = "invalid gb28181.server_ip IPv4 address";
        return false;
    }
    if (cfg.gb28181.transport != "UDP" && cfg.gb28181.transport != "TCP") {
        error = "gb28181.transport must be UDP or TCP";
        return false;
    }

    if (!bool_value(*recording, "enabled", cfg.recording.enabled, error) ||
        !string_value(*recording, "output_dir", cfg.recording.output_dir, error) ||
        !uint_value(*recording, "segment_duration_seconds", cfg.recording.segment_duration_seconds,
                    0, 86400, error) ||
        !uint_value(*recording, "segment_size_mb", cfg.recording.segment_size_mb, 0, 102400,
                    error) ||
        !uint_value(*recording, "max_queue_frames", cfg.recording.max_queue_frames, 1, 10000,
                    error))
        return false;

    return true;
}
