#pragma once
#include <stdint.h>

#include <string>
#include <vector>

#include "pal/input.h"

namespace gfx {
class FrameSink;
}

namespace pal {

constexpr int kWidth = 1920;
constexpr int kHeight = 1080;

enum class Layout { Tv, Compact };
constexpr int kCompactWidth = 1280;
constexpr int kCompactHeight = 720;
constexpr int layout_width(Layout l) { return l == Layout::Compact ? kCompactWidth : kWidth; }
constexpr int layout_height(Layout l) { return l == Layout::Compact ? kCompactHeight : kHeight; }

struct ScreenKind {
    Layout layout = Layout::Tv;
    bool pointer = false;
    bool touch = false;
};

class Clock {
public:
    virtual ~Clock() = default;
    virtual uint64_t now_us() = 0;
    uint64_t now_ms() { return now_us() / 1000; }
    virtual void sleep_ms(int ms) = 0;
};

struct LocaleInfo {
    std::string language;
    int utc_offset_s = 0;
    bool clock_24h = true;
};

class System {
public:
    virtual ~System() = default;
    virtual bool init() = 0;
    [[noreturn]] virtual void exit_app() = 0;
    virtual LocaleInfo locale() = 0;
    virtual bool exit_requested() = 0;
    virtual bool overlay_shown() = 0;
    virtual void mark(const char* stage) = 0;
    virtual void quit_deadline(int ms) = 0;
    virtual void install_crash_handler() = 0;
    virtual void shutdown() = 0;
    virtual std::string memory_report() = 0;
    virtual bool emulated() { return false; }
};

class Storage {
public:
    virtual ~Storage() = default;
    virtual std::string data_root() = 0;
    virtual std::string assets_root() = 0;
    virtual std::string system_fonts_root() { return ""; }
    virtual std::vector<std::string> removable_roots() = 0;
    virtual bool enable_removable() { return true; }
};

class Threads {
public:
    virtual ~Threads() = default;
    virtual void set_background_priority() = 0;
};

class Memory {
public:
    virtual ~Memory() = default;
    virtual uint64_t free_bytes() = 0;
    static constexpr uint64_t kLow = 32ull * 1024 * 1024;
    bool low() { return free_bytes() < kLow; }
};

class Display {
public:
    virtual ~Display() = default;
    virtual bool start(int preferred_height) = 0;
    virtual gfx::FrameSink& sink() = 0;
    virtual bool offers_resolution_choice() = 0;
    virtual bool full_resolution() = 0;
    virtual void set_full_resolution(bool full) = 0;
    virtual ScreenKind screen() { return ScreenKind(); }
};

enum class Link { Unknown, Offline, Wired, Wireless };

struct Vitals {
    int cpu_c = -1;
    int rsx_c = -1;
    int fan_percent = -1;
    Link link = Link::Unknown;
    int signal_percent = -1;
};

class Sensors {
public:
    virtual ~Sensors() = default;
    virtual Vitals read() = 0;
};

struct Limits {
    uint64_t image_budget_bytes = 64ull * 1024 * 1024;
    uint64_t image_budget_hd_bytes = 64ull * 1024 * 1024;
    int image_max_entries = 400;
    int image_loads = 6;
    int image_disk_jobs = 2;
    int cover_warm_threads = 2;
    int cover_warm_batch = 24;
    int cover_warm_pause_ms = 0;
    int cover_decode_px = 800;
    int cover_cached_px = 512;
    uint64_t catalog_budget_bytes = 0;
    uint64_t json_list_max_bytes = 0;
    int64_t max_decode_pixels = 0;
    uint64_t picture_max_bytes = 0;
};

class AudioOut {
public:
    virtual ~AudioOut() = default;
    using Render = void (*)(float* out, int frames);
    virtual bool start(Render render) = 0;
    virtual void stop() = 0;
};

class DevHooks {
public:
    virtual ~DevHooks() = default;
    virtual bool take_typed_text(std::string& out) = 0;
    // Keys typed on a physical keyboard while the on-screen keyboard is open, in order: text,
    // '\b' for Backspace, '\r' for Enter.
    virtual bool take_typed_keys(std::string& out) { return false; }
    virtual uint64_t fill_trace_min() = 0;
};

struct Services {
    Clock* clock = nullptr;
    System* system = nullptr;
    Storage* storage = nullptr;
    Threads* threads = nullptr;
    Memory* memory = nullptr;
    Display* display = nullptr;
    Input* input = nullptr;
    const Limits* limits = nullptr;
    DevHooks* dev = nullptr;
    AudioOut* audio = nullptr;
    Sensors* sensors = nullptr;
};

void install(const Services& services);
const Services& services();
bool installed();

inline Clock& clock() { return *services().clock; }
inline System& system() { return *services().system; }
inline Storage& storage() { return *services().storage; }
inline Threads& threads() { return *services().threads; }
inline Memory& memory() { return *services().memory; }
inline Display& display() { return *services().display; }
inline Input& input() { return *services().input; }
inline const Limits& limits() { return *services().limits; }

}
