#pragma once
#include "ui/screens.h"

#include <math.h>

#include <algorithm>
#include <cstring>
#include <map>
#include <memory>
#include <set>
#include <thread>

#include "core/fs.h"
#include "core/log.h"
#include "core/usb_ext.h"
#include "core/text.h"
#include "core/worker.h"
#include "gfx/draw_stats.h"
#include "gfx/image_cache.h"
#include "store/cover_warmer.h"
#include "store/covers.h"
#include "store/downloads.h"
#include "store/download_files.h"
#include "store/installer.h"
#include "store/metadata.h"
#include "store/updater.h"
#include "store/prefetch.h"
#include "store/ratings.h"
#include "ui/app.h"
#include "ui/app_icon.h"
#include "ui/i18n.h"
#include "ui/overlays.h"
#include "ui/widgets.h"
#include "core/redraw.h"

namespace ui {

using gfx::Canvas;
using gfx::Color;
using gfx::Face;
using gfx::Rect;
using store::Category;
using store::Item;
using namespace pal::buttons;

void choose_usb_drive(const Context& ctx, std::function<void()> selected);

std::string download_location_name(const std::string& path);
void open_download_location_menu(const Context& ctx);

extern bool g_refreshing;
extern bool g_lists_refreshed;
// The sorts offered, each a sort key with its direction ("Name A-Z", "Newest"), by index.
std::vector<int> sort_choices();
std::vector<int> sort_choices(Category c);
int sort_choice(const store::Config& cfg, const std::vector<int>& choices);
const char* sort_choice_label(int choice);
void set_sort_choice(store::Config& cfg, int choice);
void open_sort_menu(const Context& ctx, std::vector<int> choices);
// Filters on in Sort & filter for a tab (regions aside), and their short names for the grid header.
int active_filters(const store::Config& cfg, Category c);
std::vector<std::string> active_filter_labels(const store::Config& cfg, Category c);
std::string regions_text(const store::Config& cfg);
void open_regions_menu(const Context& ctx);
std::string language_name(const std::string& code);
void open_language_menu(const Context& ctx);
void apply_appearance(const Context& ctx, const store::Config& cfg);
bool apply_app_icon(const Context& ctx, const std::string& key, std::string& problem);
int start_tab(const Context& ctx, const store::Config& cfg);

namespace detail {

const char* box_tag(const Item& item);
bool has_scores(Category c);
gfx::Color score_color(int score);
int cover_aspect(Category c);
BoxStyle box_style(const Context& ctx, const Item& item);
std::string score_short(const Item& it);
gfx::Color score_short_color(const Item& it);

extern bool g_loading;
extern std::string g_search;
extern uint32_t g_lucky;
constexpr int kLuckyCount = 10;

void get_item_direct(const Context& ctx, const Item& item);
std::vector<Category> visible_categories(const Context& ctx);
std::string size_text(uint64_t bytes);
std::string titles_text(uint64_t n);
std::string version_text(const Item& item);
std::string duration_text(double seconds);
std::string time_left_text(double seconds);

enum class Status { None, Installed, UpdateAvailable, Installing, InstallIssue, Downloaded, InXmb, InXmbDownload, Partial, Queued, Downloading, Paused };

struct StatusInfo {
    Status status = Status::None;
    float progress = 0;
};

std::string item_install_path(const Item& item, const std::vector<store::Job>& jobs);
store::Downloads::FileState file_state(const Context& ctx, const Item& item);
FooterNote free_space_note(const Context& ctx, const Item* item);
void forget_file_states();
StatusInfo full_status(const Context& ctx, const Item& item, const std::vector<store::Job>& jobs);
const char* status_label(Status s);
std::string install_progress_text(const store::InstallTaskProgress& progress);
Color status_color(Status s);
void draw_badge(Canvas& c, int cx, int cy, int r, Status s);

std::string install_label(const Context& ctx, bool installed = false, bool update = false);
bool needs_real_ps3(const Context& ctx, const Item& item);
void draw_real_ps3_shade(Canvas& c, const Rect& r, int radius);
// Where the XMB keeps a package PKG Manager queued, and how to install it from there.
std::string install_steps(const Context& ctx, const Item& item);
void show_install_help(const Context& ctx, const Item& item, const std::string& detail = "");
void run_install(const Context& ctx, const std::string& path, const Item& item);
// A package on a USB drive (FAT32, NTFS or exFAT): installed directly when the console can lay it out itself,
// else copied to the console and queued for the XMB. Runs in the background; drive_install() reports it.
void install_from_drive(const Context& ctx, const std::string& path, const Item& item);
struct DriveInstall {
    bool known = false, active = false, copying = false, ok = false;
    uint64_t done = 0, total = 0;
    std::string message;
};
DriveInstall drive_install(const std::string& path);
void stop_drive_install(const std::string& path);
void open_install_recovery(const Context& ctx, const std::string& path, const std::string& name);

std::unique_ptr<Screen> make_store_screen(const Context& ctx, int tab, Category category);
std::unique_ptr<Screen> make_downloads_screen(const Context& ctx, int tab);
std::unique_ptr<Screen> make_settings_screen(const Context& ctx, int tab);
std::unique_ptr<Screen> make_about_screen(const Context& ctx);

}
}
