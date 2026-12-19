#pragma once

#include <string>

namespace platform {

bool parse_live_log_target(const std::string& text, unsigned char address[4], unsigned short* port);
void start_live_log(const std::string& data_root);
void stop_live_log();

enum class LiveCommand { None, Quit };
LiveCommand parse_live_command(const std::string& text);
void request_remote_exit();

}
