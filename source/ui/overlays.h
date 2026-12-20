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

// Buttons beside the text field, such as I'm feeling lucky on the search keyboard. Pressing one closes
// the keyboard and passes the text typed so far.
struct KeyboardExtra {
    std::string label;
    std::function<void(const std::string&)> run;
};

void open_keyboard(const Context& ctx, const std::string& title, const std::string& initial, KeyboardKind kind,
                   std::function<void(const std::string&)> done, std::vector<KeyboardExtra> extras = {});

struct MenuItem {
    std::string label;
    std::function<std::string()> value;
    std::function<void()> activate;
    std::function<void(int)> adjust;
    bool stay_open = false;
    bool destructive = false;
    // Opens a list to choose from: drawn with a › after its value.
    bool submenu = false;
    // A section title: drawn small, never focused.
    bool heading = false;
    // When set, the row is listed only while it returns true.
    std::function<bool()> shown;
    std::function<bool()> disabled;
};

inline MenuItem menu_heading(const std::string& label) {
    MenuItem h{label, nullptr, nullptr, nullptr};
    h.heading = true;
    return h;
}

// focus: the row focused when it opens, such as the current choice in a list to choose from.
void open_menu(const Context& ctx, const std::string& title, std::vector<MenuItem> items, const std::string& subtitle = "",
               int focus = 0);
// A full screen about a launch that did not finish starting, made to be photographed for a bug report:
// the step it stopped at, the version, and the last lines of that launch's log. In English whatever the
// language, so the photo reads the same in any report. X or O closes it.
void offer_update(const Context& ctx);
// After a new version is downloaded: its changes and how to install it, with Quit to go to the XMB.
void show_update_ready(const Context& ctx);
void show_update_download(const Context& ctx);
void offer_usb_cleanup(const Context& ctx);
// Sends downloads that just finished on the console's drive to the XMB, when the setting is on.
void send_finished_downloads(const Context& ctx);
void show_startup_report(const Context& ctx, const std::string& step, const std::string& version,
                         std::vector<std::string> log_lines);

void confirm(const Context& ctx, const std::string& title, const std::string& message, const std::string& yes_label,
             std::function<void()> yes);

}
