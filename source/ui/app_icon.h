#pragma once

#include <string>
#include <vector>

namespace ui {

struct Context;

struct AppIcon {
    const char* key;
    const char* label;
};
const std::vector<AppIcon>& app_icons();
int app_icon_index(const std::string& key);
bool app_icon_in_colour(const std::string& key);
std::string app_icon_key(int index, bool colour);
bool read_app_icon(const Context& ctx, const std::string& key, std::string& png);

}
