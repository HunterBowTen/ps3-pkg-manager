#include "platform/host.h"
#include "platform/posix_desktop.h"
#include "platform/services.h"

#include "core/redraw.h"

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <sys/stat.h>
#include <unistd.h>

#include <chrono>
#include <thread>

#include <algorithm>
#include <memory>
#include <atomic>
#include <deque>
#include <map>
#include <vector>

#include "core/fs.h"
#include "gfx/frame_sink.h"
#include "gfx/canvas.h"
#include "core/log.h"
#include "core/text.h"
#include "core/worker.h"
#include "miniz.h"

namespace platform {

namespace {

using namespace pal::buttons;
using pal::Pad;
constexpr int kWidth = pal::kWidth;
constexpr int kHeight = pal::kHeight;

int frame_width();
int frame_height();
uint64_t now_ms();
std::string data_root();
void install_crash_handler();


namespace {

std::vector<uint32_t> g_canvas;
std::deque<std::string> g_script;
std::string g_shot_dir = ".", g_pending_shot, g_typed;
bool g_have_typed = false, g_quit = false;
uint32_t g_held = 0;
Pad g_sticks;
uint64_t g_step_until = 0;
std::string g_root;

const std::map<std::string, uint32_t> kButtons = {
    {"up", kUp},         {"down", kDown}, {"left", kLeft}, {"right", kRight}, {"x", kCross},
    {"o", kCircle},      {"square", kSquare}, {"triangle", kTriangle}, {"l1", kL1}, {"r1", kR1},
    {"l2", kL2},         {"r2", kR2},     {"start", kStart}, {"select", kSelect}, {"r3", kR3}, {"l3", kL3},
};

void usb_step(const std::string& step) {
    const char* root = getenv("PKGM_USB_ROOT");
    if (!root) return;
    const auto parts = lib::split(step, ':');
    const std::string base = root;
    if (parts[0] == "usb-out" && parts.size() == 2) {
        const std::string slot = base + "/usb" + parts[1], aside = base + "/.unplugged-" + parts[1];
        if (rename(slot.c_str(), aside.c_str()) == 0) mkdir(slot.c_str(), 0755);
        LOG("host: unplugged %s", slot.c_str());
    } else if (parts[0] == "usb-in" && parts.size() == 3) {
        const std::string aside = base + "/.unplugged-" + parts[1], slot = base + "/usb" + parts[2];
        rmdir(slot.c_str());
        rename(aside.c_str(), slot.c_str());
        LOG("host: plugged into %s", slot.c_str());
    }
}

bool save_png(const std::string& path) {
    const int fw = frame_width(), fh = frame_height();
    std::vector<uint8_t> rgb((size_t)fw * fh * 3);
    for (size_t i = 0; i < (size_t)fw * fh; ++i) {
        const uint32_t p = g_canvas[i];
        rgb[i * 3] = (uint8_t)(p >> 16);
        rgb[i * 3 + 1] = (uint8_t)(p >> 8);
        rgb[i * 3 + 2] = (uint8_t)p;
    }
    size_t size = 0;
    void* png = tdefl_write_image_to_png_file_in_memory_ex(rgb.data(), fw, fh, 3, &size, 6, MZ_FALSE);
    if (!png) return false;
    FILE* f = fopen(path.c_str(), "wb");
    const bool ok = f && fwrite(png, 1, size, f) == size;
    if (f) fclose(f);
    mz_free(png);
    return ok;
}

}

int g_frame_w = kWidth, g_frame_h = kHeight;

bool init() {
    g_canvas.assign((size_t)kWidth * kHeight, 0xFF000000);
    const char* root = getenv("PKGM_DATA");
    g_root = root ? root : "/tmp/pkg-manager-host";
    lib::make_dirs(g_root);
    lib::log_open(g_root + "/pkg-manager.log");
    if (getenv("PKGM_DEBUG")) lib::log_set_debug(true);
    return true;
}

void shutdown() {}

[[noreturn]] void exit_app() {
    fflush(stdout);
    fflush(stderr);
    _exit(0);
}
bool exit_requested() { return g_quit; }
void idle_frame() {}
int animation_interval_ms() {
    static const int ms = getenv("PKGM_CONSOLE_LIMITS") ? 250 : 0;
    return ms;
}
bool system_overlay() { return false; }
void mark(const char*) {}

gfx::GpuLink* gpu() { return nullptr; }
void submit() {}
uint32_t* canvas() { return g_canvas.data(); }

int output_height() {
    const char* e = getenv("PKGM_RESOLUTION");
    return e ? atoi(e) : 1080;
}

bool video_start(int preferred) {
    const int h = preferred ? preferred : output_height();
    g_frame_h = h <= 720 ? 720 : h >= 2160 ? 2160 : 1080;
    g_frame_w = g_frame_h * 16 / 9;
    g_canvas.assign((size_t)g_frame_w * g_frame_h, 0xFF000000);
    gfx::set_render_scale((float)g_frame_h / kHeight);
    LOG("video: %dx%d", g_frame_w, g_frame_h);
    return true;
}

int frame_width() { return g_frame_w; }
int frame_height() { return g_frame_h; }

void present() {
    if (!g_pending_shot.empty()) {
        const std::string path = lib::join_path(g_shot_dir, g_pending_shot + ".png");
        LOG(save_png(path) ? "screenshot %s" : "screenshot FAILED %s", path.c_str());
        g_pending_shot.clear();
    }
    usleep(16000);
}

Pad read_pad() {
    Pad pad;
    const uint64_t now = now_ms();
    if (now < g_step_until) {
        pad = g_sticks;
        pad.buttons = g_held;
        return pad;
    }
    g_held = 0;
    g_sticks = Pad{};
    if (!g_pending_shot.empty()) return pad;
    while (!g_script.empty()) {
        const std::string step = g_script.front();
        if (step == "idle") {
            static int quiet = 0;
            if (lib::jobs_in_flight() > 0) { quiet = 0; return pad; }
            if (++quiet < 6) return pad;
            quiet = 0;
            g_script.pop_front();
            continue;
        }
        g_script.pop_front();
        if (step == "quit") { g_quit = true; break; }
        if (step == "crash") {
            LOG("crashing on purpose (script step)");
            *(volatile int*)nullptr = 1;
        }
        if (lib::starts_with(step, "wait:")) {
            g_step_until = now + atoi(step.c_str() + 5);
            return pad;
        }
        if (lib::starts_with(step, "shot:")) {
            g_pending_shot = step.substr(5);
            lib::request_redraw();
            g_step_until = now + 50;
            return pad;
        }
        if (lib::starts_with(step, "usb-out:") || lib::starts_with(step, "usb-in:")) {
            usb_step(step);
            continue;
        }
        if (lib::starts_with(step, "text:")) {
            g_typed = lib::replace_all(step.substr(5), "_", " ");
            g_have_typed = true;
            continue;
        }
        if (lib::starts_with(step, "stick:")) {
            const auto parts = lib::split(step, ':');
            if (parts.size() == 5) {
                const int x = std::max(-128, std::min(127, atoi(parts[2].c_str())));
                const int y = std::max(-128, std::min(127, atoi(parts[3].c_str())));
                if (parts[1] == "r") { g_sticks.rx = x; g_sticks.ry = y; }
                else { g_sticks.lx = x; g_sticks.ly = y; }
                g_step_until = now + std::max(1, atoi(parts[4].c_str()));
                return g_sticks;
            }
        }
        if (lib::starts_with(step, "hold:")) {
            const auto parts = lib::split(step, ':');
            auto found = parts.size() == 3 ? kButtons.find(parts[1]) : kButtons.end();
            if (found != kButtons.end()) {
                g_held = found->second;
                g_step_until = now + atoi(parts[2].c_str());
                pad.buttons = g_held;
                return pad;
            }
        }
        auto found = kButtons.find(step);
        if (found != kButtons.end()) {
            g_held = found->second;
            g_step_until = now + 34;
            pad.buttons = g_held;
            g_script.push_front("wait:34");
            return pad;
        }
        fprintf(stderr, "unknown script step: %s\n", step.c_str());
    }
    if (g_quit || (g_script.empty() && getenv("PKGM_EXIT_AT_END"))) {
        g_quit = true;
        pad.buttons = 0;
    }
    return pad;
}

void install_crash_handler() { install_posix_crash_handler(data_root()); }

bool enable_usb_access() { return true; }

int utc_offset_seconds() {
    const time_t now = time(nullptr);
    tm local{};
    localtime_r(&now, &local);
    return (int)local.tm_gmtoff;
}

bool clock_24h() { return true; }

uint64_t now_us() {
    timespec ts{};
    clock_gettime(CLOCK_MONOTONIC, &ts);
    static const uint64_t start = (uint64_t)ts.tv_sec * 1000000 + ts.tv_nsec / 1000;
    return (uint64_t)ts.tv_sec * 1000000 + ts.tv_nsec / 1000 - start;
}

uint64_t now_ms() {
    timespec ts{};
    clock_gettime(CLOCK_MONOTONIC, &ts);
    static const uint64_t start = (uint64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
    return (uint64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000 - start;
}

void sleep_ms(int ms) { usleep(ms * 1000); }


std::string data_root() { return g_root; }
void quit_deadline(int ms) {
    std::thread([ms] {
        std::this_thread::sleep_for(std::chrono::milliseconds(ms));
        LOG("quit: still running after %d ms: ending the process", ms);
        lib::log_flush();
        _exit(0);
    }).detach();
}
bool full_resolution() { return true; }

std::string system_language() {
    const char* lang = getenv("PKGM_LANG");
    return lang && *lang ? lang : "en";
}

std::string assets_root() {
    const char* assets = getenv("PKGM_ASSETS");
    return assets ? assets : "assets";
}

std::vector<std::string> usb_mount_points() {
    std::vector<std::string> slots;
    if (const char* root = getenv("PKGM_USB_ROOT"))
        for (int i = 0; i < 8; ++i) slots.push_back(std::string(root) + "/usb" + std::to_string(i));
    return slots;
}

void background_thread_priority() {}
std::string memory_report() { return "host"; }
uint64_t free_memory_bytes() { return UINT64_MAX; }

namespace {
const int kSlowFsMs = getenv("PKGM_SLOW_FS") ? atoi(getenv("PKGM_SLOW_FS")) : 0;
const char* const kFsTrace = getenv("PKGM_FS_TRACE");
void host_fs_call(const std::string& path, bool ui_thread) {
    if (kFsTrace && (ui_thread || strcmp(kFsTrace, "ui") != 0))
        fprintf(stderr, "fs%s: %s\n", ui_thread ? "[ui]" : "", path.c_str());
    if (kSlowFsMs > 0) usleep((useconds_t)kSlowFsMs * 1000);
}
}

pal::Limits limits() {
    pal::Limits l;
    const bool console = getenv("PKGM_CONSOLE_LIMITS") != nullptr;
    l.image_budget_bytes = l.image_budget_hd_bytes = (console ? 64ull : 160ull) * 1024 * 1024;
    l.image_loads = 6;
    l.cover_decode_px = 800;
    l.cover_cached_px = 512;
    return l;
}

}

lib::FsPolicy fs_policy() {
    lib::FsPolicy p;
    p.free_space = posix_free_space;
    if (kSlowFsMs > 0 || kFsTrace) p.on_call = host_fs_call;
    return p;
}

lib::LogPolicy log_policy() {
    lib::LogPolicy p;
    p.echo_stderr = true;
    p.force_debug = getenv("PKGM_DEBUG") != nullptr;
    return p;
}

namespace {

class HostClock final : public pal::Clock {
public:
    uint64_t now_us() override { return platform::now_us(); }
    void sleep_ms(int ms) override { platform::sleep_ms(ms); }
};

class HostSystem final : public pal::System {
public:
    bool init() override { return platform::init(); }
    [[noreturn]] void exit_app() override { platform::exit_app(); }
    pal::LocaleInfo locale() override {
        pal::LocaleInfo info;
        info.language = platform::system_language();
        info.utc_offset_s = platform::utc_offset_seconds();
        info.clock_24h = platform::clock_24h();
        return info;
    }
    bool exit_requested() override { return platform::exit_requested(); }
    bool overlay_shown() override { return platform::system_overlay(); }
    void mark(const char* stage) override { platform::mark(stage); }
    void quit_deadline(int ms) override { platform::quit_deadline(ms); }
    void install_crash_handler() override { platform::install_crash_handler(); }
    void shutdown() override { platform::shutdown(); }
    std::string memory_report() override { return platform::memory_report(); }
};

class HostStorage final : public pal::Storage {
public:
    std::string data_root() override { return platform::data_root(); }
    std::string assets_root() override { return platform::assets_root(); }
    std::vector<std::string> removable_roots() override { return platform::usb_mount_points(); }
    bool enable_removable() override { return platform::enable_usb_access(); }
};

class HostThreads final : public pal::Threads {
public:
    void set_background_priority() override { platform::background_thread_priority(); }
};

class HostMemory final : public pal::Memory {
public:
    uint64_t free_bytes() override { return platform::free_memory_bytes(); }
};

class HostInput final : public pal::Input {
public:
    pal::Pad read() override { return platform::read_pad(); }
    const pal::ButtonLabels& labels() override { return labels_; }

private:
    pal::ButtonLabels labels_;
};

class HostDevHooks final : public pal::DevHooks {
public:
    bool take_typed_text(std::string& out) override { return host::take_typed_text(out); }
    uint64_t fill_trace_min() override {
        const char* value = getenv("PKGM_FILL_TRACE");
        return value ? (uint64_t)std::max(1, atoi(value)) : 0;
    }
};

class HostPresenter final : public gfx::FramePresenter {
public:
    int pixel_width() const override { return platform::frame_width(); }
    int pixel_height() const override { return platform::frame_height(); }
    uint32_t* pixels() override { return platform::canvas(); }
    void show() override {
        if (platform::gpu()) platform::submit();
        else platform::present();
    }
    void idle() override { platform::idle_frame(); }
    int animation_interval_ms() const override { return platform::animation_interval_ms(); }
};

class HostDisplay final : public pal::Display {
public:
    bool start(int preferred_height) override {
        if (!platform::video_start(preferred_height)) return false;
        if (gfx::GpuLink* link = platform::gpu())
            sink_.reset(new gfx::HybridSink(presenter_, *link, pal::kWidth, pal::kHeight));
        else
            sink_.reset(new gfx::SoftwareSink(presenter_, pal::kWidth, pal::kHeight));
        return true;
    }
    gfx::FrameSink& sink() override { return *sink_; }
    bool offers_resolution_choice() override { return false; }
    bool full_resolution() override { return platform::full_resolution(); }
    void set_full_resolution(bool) override {}

private:
    HostPresenter presenter_;
    std::unique_ptr<gfx::FrameSink> sink_;
};

HostClock g_clock_service;
HostSystem g_system_service;
HostStorage g_storage_service;
HostThreads g_threads_service;
HostMemory g_memory_service;
HostDisplay g_display_service;
HostInput g_input_service;
HostDevHooks g_dev_service;
pal::Limits g_limits_service;

}

pal::Services services() {
    pal::Services s;
    s.clock = &g_clock_service;
    s.system = &g_system_service;
    s.storage = &g_storage_service;
    s.threads = &g_threads_service;
    s.memory = &g_memory_service;
    s.display = &g_display_service;
    s.input = &g_input_service;
    s.dev = &g_dev_service;
    g_limits_service = limits();
    s.limits = &g_limits_service;
    return s;
}

}

namespace host {

void set_script(const std::string& script, const std::string& shot_dir) {
    for (const auto& step : lib::split(script, ' '))
        if (!step.empty()) platform::g_script.push_back(step);
    platform::g_shot_dir = shot_dir;
    lib::make_dirs(shot_dir);
}

bool quit_requested() { return platform::g_quit; }

bool take_typed_text(std::string& out) {
    if (!platform::g_have_typed) return false;
    platform::g_have_typed = false;
    out = platform::g_typed;
    return true;
}

}
