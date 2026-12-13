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

// A button beside the text field, such as I'm feeling lucky on the search keyboard. Pressing it closes
// the keyboard and passes the text typed so far.
struct KeyboardExtra {
    std::string label;
    std::function<void(const std::string&)> run;
};

void open_keyboard(const Context& ctx, const std::string& title, const std::string& initial, KeyboardKind kind,
                   std::function<void(const std::string&)> done, KeyboardExtra extra = {});

struct MenuItem {
    std::string label;
    std::function<std::string()> value;
    std::function<void()> activate;
    std::function<void(int)> adjust;
    bool stay_open = false;
    bool destructive = false;
};

void open_menu(const Context& ctx, const std::string& title, std::vector<MenuItem> items, const std::string& subtitle = "");
// A full screen about a launch that did not finish starting, made to be photographed for a bug report:
// the step it stopped at, the version, and the last lines of that launch's log. In English whatever the
// language, so the photo reads the same in any report. X or O closes it.
void show_startup_report(const Context& ctx, const std::string& step, const std::string& version,
                         std::vector<std::string> log_lines);

void confirm(const Context& ctx, const std::string& title, const std::string& message, const std::string& yes_label,
             std::function<void()> yes);

}
