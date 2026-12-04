#pragma once
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "ui/context.h"
#include "ui/screen.h"
#include "ui/widgets.h"

namespace ui {

enum class KeyboardKind { Text, Url, Password };

void open_keyboard(const Context& ctx, const std::string& title, const std::string& initial, KeyboardKind kind,
                   std::function<void(const std::string&)> done);

struct MenuItem {
    std::string label;
    std::function<std::string()> value;
    std::function<void()> activate;
    std::function<void(int)> adjust;
    bool stay_open = false;
    bool destructive = false;
};

void open_menu(const Context& ctx, const std::string& title, std::vector<MenuItem> items, const std::string& subtitle = "");
void confirm(const Context& ctx, const std::string& title, const std::string& message, const std::string& yes_label,
             std::function<void()> yes);

}
