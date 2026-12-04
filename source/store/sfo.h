#pragma once
#include <string>

namespace store {

std::string sfo_string(const std::string& bytes, const std::string& key);
int compare_app_versions(const std::string& left, const std::string& right);

}
