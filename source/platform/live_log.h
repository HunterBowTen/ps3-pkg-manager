#pragma once

#include <string>

namespace platform {

bool parse_live_log_target(const std::string& text, unsigned char address[4], unsigned short* port);
void start_live_log(const std::string& data_root);

}
