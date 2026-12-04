#pragma once
#include <string>

namespace store::xmb_tasks {

enum class Kind { Install, Download };

void set_roots(const std::string& install_root, const std::string& download_root);
bool has(Kind kind, const std::string& key);
void invalidate();

}
