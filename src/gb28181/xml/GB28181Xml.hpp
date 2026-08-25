#pragma once

#include "config/Config.h"

#include <cstdint>
#include <string>

namespace gb28181::xml {

bool parse_command(const std::string& body, std::string& command, std::string& sn);

std::string make_keepalive(uint32_t sequence, const GB28181Config& config);
std::string make_catalog(const std::string& sn, const GB28181Config& config);
std::string make_device_info(const std::string& sn, const GB28181Config& config);
std::string make_device_status(const std::string& sn, const GB28181Config& config);

} // namespace gb28181::xml
