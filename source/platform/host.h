#pragma once
#ifdef LIB_HOST
#include <stdint.h>

#include <string>
#include <vector>

namespace host {

void set_script(const std::string& script, const std::string& shot_dir);
bool quit_requested();
bool take_typed_text(std::string& out);

}
#endif
