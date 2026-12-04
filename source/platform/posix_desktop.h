#pragma once

#include <stdint.h>

#include <string>

namespace platform {

void install_posix_crash_handler(const std::string& data_root);
bool posix_free_space(const std::string& path, uint64_t& bytes);

}
