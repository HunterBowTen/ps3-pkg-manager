#include "platform/posix_desktop.h"
#include "platform/sdl/sdl.h"
#include "platform/services.h"

#define SDL_MAIN_HANDLED
#include <SDL.h>

#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <thread>

#include "core/fs.h"
#include "core/log.h"

namespace platform {

namespace {

std::string g_data_root, g_assets_root;

const char* env(const char* name) {
    const char* v = getenv(name);
    return v && *v ? v : nullptr;
}

std::string without_slash(std::string path) {
#ifdef _WIN32
    for (char& c : path)
        if (c == '\\') c = '/';
#endif
    while (path.size() > 1 && path.back() == '/') path.pop_back();
    return path;
}

std::string preferred_language() {
    if (const char* lang = env("PKGM_LANG")) return lang;
    if (SDL_Locale* locales = SDL_GetPreferredLocales()) {
        std::string out;
        if (locales[0].language) {
            out = locales[0].language;
            if ((out == "pt" || out == "zh") && locales[0].country) out += std::string("-") + locales[0].country;
        }
        SDL_free(locales);
        if (!out.empty()) return out;
    }
    return "en";
}

class Clock final : public pal::Clock {
public:
    uint64_t now_us() override {
        return (uint64_t)std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - start_)
            .count();
    }
    void sleep_ms(int ms) override { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }

private:
    std::chrono::steady_clock::time_point start_ = std::chrono::steady_clock::now();
};

bool init_sdl();
[[noreturn]] void exit_now();
std::string data_root();
std::string assets_root();
void install_crash_handler();
std::string memory_report();

class System final : public pal::System {
public:
    bool init() override { return init_sdl(); }
    [[noreturn]] void exit_app() override { exit_now(); }
    pal::LocaleInfo locale() override {
        pal::LocaleInfo info;
        info.language = language_;
        const time_t now = time(nullptr);
        tm local{};
        localtime_r(&now, &local);
#ifdef _WIN32
        tm utc{};
        gmtime_r(&now, &utc);
        utc.tm_isdst = local.tm_isdst;
        info.utc_offset_s = (int)(now - mktime(&utc));
#else
        info.utc_offset_s = (int)local.tm_gmtoff;
#endif
        info.clock_24h = true;
        return info;
    }
    bool exit_requested() override { return sdl::quit_requested(); }
    bool overlay_shown() override { return false; }
    void mark(const char*) override {}
    void quit_deadline(int ms) override {
        std::thread([ms] {
            std::this_thread::sleep_for(std::chrono::milliseconds(ms));
            LOG("quit: still running after %d ms: ending the process", ms);
            lib::log_flush();
            _exit(0);
        }).detach();
    }
    void install_crash_handler() override { platform::install_crash_handler(); }
    void shutdown() override {}
    std::string memory_report() override { return platform::memory_report(); }



    std::string language_ = "en";
};

class Storage final : public pal::Storage {
public:
    std::string data_root() override { return platform::data_root(); }
    std::string assets_root() override { return platform::assets_root(); }
    std::vector<std::string> removable_roots() override {
        std::vector<std::string> slots;
        if (const char* root = env("PKGM_USB_ROOT"))
            for (int i = 0; i < 8; ++i) slots.push_back(std::string(root) + "/usb" + std::to_string(i));
        return slots;
    }
};

class Threads final : public pal::Threads {
public:
    void set_background_priority() override { SDL_SetThreadPriority(SDL_THREAD_PRIORITY_LOW); }
};

class Memory final : public pal::Memory {
public:
    uint64_t free_bytes() override { return UINT64_MAX; }
};

class Sensors final : public pal::Sensors {
public:
    pal::Vitals read() override {
        pal::Vitals v;
        const char* fake = env("PKGM_SENSORS");
        if (fake && sscanf(fake, "%d,%d,%d,%d", &v.cpu_c, &v.rsx_c, &v.fan_percent, &v.signal_percent) >= 1)
            v.link = v.signal_percent >= 0 ? pal::Link::Wireless : pal::Link::Wired;
        return v;
    }
};

class DevHooks final : public pal::DevHooks {
public:
    bool take_typed_text(std::string& out) override { return sdl::take_typed_text(out); }
    bool take_typed_keys(std::string& out) override { return sdl::take_typed_keys(out); }
    uint64_t fill_trace_min() override {
        const char* value = env("PKGM_FILL_TRACE");
        return value ? (uint64_t)std::max(1, atoi(value)) : 0;
    }
};

Clock g_clock;
System g_system;
Storage g_storage;
Threads g_threads;
Memory g_memory;
Sensors g_sensors;
DevHooks g_dev;
pal::Limits g_limits;

bool init_sdl() {
    SDL_SetMainReady();
    SDL_SetHint(SDL_HINT_GAMECONTROLLER_USE_BUTTON_LABELS, "1");
    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "1");
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMECONTROLLER | SDL_INIT_EVENTS) != 0) {
        fprintf(stderr, "SDL_Init: %s\n", SDL_GetError());
        return false;
    }
    g_system.language_ = preferred_language();
    lib::make_dirs(data_root());
    lib::log_open(lib::join_path(data_root(), "pkg-manager.log"));
    if (env("PKGM_DEBUG")) lib::log_set_debug(true);
    return true;
}

[[noreturn]] void exit_now() {
    fflush(stdout);
    fflush(stderr);
    _exit(0);
}

std::string data_root() {
    if (g_data_root.empty()) {
        if (const char* root = env("PKGM_DATA")) {
            g_data_root = without_slash(root);
        } else if (char* pref = SDL_GetPrefPath("HunterBowTen", "PKG Manager")) {
            g_data_root = without_slash(pref);
            SDL_free(pref);
        } else {
            g_data_root = "pkg-manager-data";
        }
    }
    return g_data_root;
}

std::string assets_root() {
    if (g_assets_root.empty()) {
        if (const char* assets = env("PKGM_ASSETS")) {
            g_assets_root = without_slash(assets);
        } else {
            std::string base;
            if (char* p = SDL_GetBasePath()) {
                base = p;
                SDL_free(p);
            }
            for (const std::string& dir : {base + "assets", base + "../Resources/assets", std::string("assets")})
                if (lib::dir_exists(lib::join_path(dir, "fonts"))) {
                    g_assets_root = without_slash(dir);
                    break;
                }
            if (g_assets_root.empty()) g_assets_root = base + "assets";
        }
    }
    return g_assets_root;
}

void install_crash_handler() { install_posix_crash_handler(data_root()); }

std::string memory_report() {
    SDL_version v;
    SDL_GetVersion(&v);
    const char* driver = SDL_GetCurrentVideoDriver();
    char text[160];
    snprintf(text, sizeof text, "SDL %d.%d.%d (%s), %d MB RAM", v.major, v.minor, v.patch,
             driver ? driver : "no video", SDL_GetSystemRAM());
    return text;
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

pal::Display& sdl_display();
pal::Input& sdl_input();
pal::AudioOut& sdl_audio();

lib::FsPolicy fs_policy() {
    lib::FsPolicy p;
    p.free_space = posix_free_space;
    return p;
}

lib::LogPolicy log_policy() {
    lib::LogPolicy p;
    p.echo_stderr = true;
    p.force_debug = env("PKGM_DEBUG") != nullptr;
    return p;
}

pal::Services services() {
    pal::Services s;
    s.clock = &g_clock;
    s.system = &g_system;
    s.storage = &g_storage;
    s.threads = &g_threads;
    s.memory = &g_memory;
    s.sensors = &g_sensors;
    s.display = &sdl_display();
    s.input = &sdl_input();
    s.dev = &g_dev;
    s.audio = &sdl_audio();
    g_limits = limits();
    s.limits = &g_limits;
    return s;
}

}
