#include "platform/services.h"

#include "core/redraw.h"
#include "core/audio.h"

#include <malloc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <mutex>
#include <cstdlib>
#include <vector>

#include <io/pad.h>
#include <ppu-lv2.h>
#include <sys/process.h>
#include <sys/systime.h>
#include <lv2/sysfs.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/thread.h>
#include <sysmodule/sysmodule.h>
#include <sysutil/sysutil.h>
#include <sys/heap_config.h>
#include <net/netctl.h>

#include "core/fs.h"
#include "gfx/frame_sink.h"
#include "core/log.h"
#include "core/usb_ext.h"
#include "gfx/canvas.h"
#include "gfx/gpu.h"
#include "platform/live_log.h"
#include "platform/rsx_renderer.h"
#include "platform/rsxutil.h"

#ifndef PS3_APPID
#define PS3_APPID "PKG228000"
#endif
#define PS3_GAME_DIR "/dev_hdd0/game/" PS3_APPID

constexpr uint64_t kHeapBytes = UINT64_C(150) * 1024 * 1024;
PS3TC_HEAP_SIZE(kHeapBytes);

namespace platform {

namespace {

using namespace pal::buttons;
using pal::Pad;
constexpr int kWidth = pal::kWidth;
constexpr int kHeight = pal::kHeight;
constexpr const char* kFullResolutionFile = "render-1080";

int frame_width();
int frame_height();
void present();
void set_display_resting(bool resting);
uint64_t now_ms();
std::string data_root();
std::string memory_report();
void watch_heap();
bool emulated();


namespace {

std::atomic<bool> g_exit{false};
std::vector<uint32_t> g_canvas;
void* g_host_memory = nullptr;
bool g_video = false;
constexpr const char* kRendererCpuFile = "renderer_cpu";
constexpr const char* kGpuLayersOnlyFile = "gpu_layers_only";
constexpr const char* kGpuShapeProgramFile = "gpu_shape_program";
bool g_rsx_renderer = false;
bool g_circle_enter = false;
Pad g_last_pad;
void poll_pads();
s32 g_main_priority = 1000;
uint64_t g_last_present = 0;
std::mutex g_display_lock;
std::atomic<bool> g_display_running{false};
std::atomic<bool> g_display_exited{false};
std::atomic<bool> g_display_resting{false};
pthread_t g_display_thread;

std::atomic<bool> g_overlay_menu{false}, g_overlay_draw{false};

void on_system_event(u64 status, u64 param, void* user) {
    (void)param;
    (void)user;
    switch (status) {
        case SYSUTIL_EXIT_GAME: g_exit = true; break;
        case SYSUTIL_MENU_OPEN: g_overlay_menu = true; break;
        case SYSUTIL_MENU_CLOSE: g_overlay_menu = false; break;
        case SYSUTIL_DRAW_BEGIN: g_overlay_draw = true; break;
        case SYSUTIL_DRAW_END: g_overlay_draw = false; break;
        default: break;
    }
    LOG("system event 0x%04x", (unsigned)status);
    lib::request_redraw();
}

std::atomic<const char*> g_stage{"start"};
std::atomic<uint64_t> g_stage_since{0};
const char* const kDisplayResting = "resting";
std::atomic<const char*> g_display_step{kDisplayResting};
std::atomic<uint64_t> g_display_step_since{0};
std::atomic<bool> g_display_in_rsx{false};
void display_step(const char* step) {
    g_display_step = step;
    g_display_step_since = now_ms();
}

void* watchdog(void*) {
    const char* reported = nullptr;
    uint64_t reported_since = 0, next_report = 0;
    for (;;) {
        usleep(250 * 1000);
        watch_heap();
        const char* stage = g_stage.load();
        const uint64_t since = g_stage_since.load(), now = now_ms();
        if (stage != reported || since != reported_since) {
            reported = stage;
            reported_since = since;
            next_report = 500;
        }
        const uint64_t stuck = now - since;
        if (stuck >= next_report) {
            LOG("watchdog: main thread in \"%s\" for %llu ms (overlay %d)", stage, (unsigned long long)stuck,
                (int)(g_overlay_menu || g_overlay_draw));
            next_report = next_report < 4000 ? next_report * 2 : next_report + 10000;
        }
        static const char* display_reported = nullptr;
        static uint64_t display_since_reported = 0, display_next = 500;
        const char* step = g_display_step.load();
        const uint64_t step_since = g_display_step_since.load();
        if (step != display_reported || step_since != display_since_reported) {
            display_reported = step;
            display_since_reported = step_since;
            display_next = 500;
        }
        if (step != kDisplayResting && step_since && step_since <= now && now - step_since >= display_next) {
            LOG("watchdog: display thread in \"%s\" for %llu ms", step, (unsigned long long)(now - step_since));
            lib::log_flush();
            display_next = display_next < 4000 ? display_next * 2 : display_next + 10000;
        }
    }
    return nullptr;
}

int system_param(int id, int fallback) {
    s32 value = 0;
    return sysUtilGetSystemParamInt(id, &value) == 0 ? value : fallback;
}

}

namespace {
constexpr uint64_t kReserveBytes = 8 * 1024 * 1024;
constexpr uint64_t kRoomToRefillReserve = 40 * 1024 * 1024;
std::atomic<void*> g_memory_reserve{nullptr};
std::atomic<uint64_t> g_heap_in_use{0};

void on_out_of_memory() {
    if (void* reserve = g_memory_reserve.exchange(nullptr)) {
        free(reserve);
        LOG("memory: EXHAUSTED, 8 MB emergency reserve released (%s)", memory_report().c_str());
        return;
    }
    LOG("memory: EXHAUSTED again, nothing left to release");
    std::set_new_handler(nullptr);
}

uint64_t heap_room(uint64_t in_use) { return kHeapBytes - std::min(kHeapBytes, in_use); }
}

bool init() {
    g_memory_reserve = malloc(kReserveBytes);
    std::set_new_handler(on_out_of_memory);
    const s32 registered = cellSysutilRegisterCallback(SYSUTIL_EVENT_SLOT0, on_system_event, nullptr);
    sys_ppu_thread_t self;
    if (sysThreadGetId(&self) == 0) sysThreadGetPriority(self, &g_main_priority);
    lib::make_dirs(data_root());
    lib::log_open(data_root() + "/pkg-manager.log");
    if (lib::remove_file(PS3_GAME_DIR "/SND0.AT3")) LOG("xmb: removed the preview music");
    LOG("system events: callback registered 0x%08x", (unsigned)registered);
#if PKGM_DEBUG_LOG_DEFAULT
    lib::log_set_debug(true);
#endif
    ioPadInit(7);
    g_circle_enter = system_param(SYSUTIL_SYSTEMPARAM_ID_ENTER_BUTTON_ASSIGN, 1) == 0;
    LOG("threads: main priority %d", (int)g_main_priority);
    pthread_t thread;
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setstacksize(&attr, 64 * 1024);
    if (pthread_create(&thread, &attr, watchdog, nullptr) == 0) pthread_detach(thread);
    pthread_attr_destroy(&attr);
    return true;
}

void mark(const char* stage) {
    g_stage = stage;
    g_stage_since = now_ms();
}

void shutdown() {
    mark("closing the display: live log");
    stop_live_log();
    mark("closing the display: sound");
    lib::audio::stop();
    mark("closing the display: USB drives");
    lib::usb_ext::shutdown();
    mark("closing the display: display thread");
    bool display_stopped = true;
    if (g_video) {
        g_display_running = false;
        const uint64_t start = now_ms();
        while (!g_display_exited && now_ms() - start < 1000) usleep(5000);
        display_stopped = g_display_exited;
        if (display_stopped) {
            LOG("quit: display thread stopped after %llu ms", (unsigned long long)(now_ms() - start));
        } else {
            LOG("quit: display thread still in \"%s\" after 1 s; not waited for (RSX work under way: %d)",
                g_display_step.load(), (int)g_display_in_rsx.load());
        }
        lib::log_flush();
    }
    mark("closing the display: RSX");
    if (g_video && (display_stopped || !g_display_in_rsx)) ps3video::shutdown();
    mark("closing the display: pads");
    ioPadEnd();
    cellSysutilUnregisterCallback(SYSUTIL_EVENT_SLOT0);
}

static void stop_display_for_exit(int wait_ms) {
    if (!g_video || g_display_exited) return;
    g_display_running = false;
    int waited = 0;
    while (!g_display_exited && waited < wait_ms) {
        usleep(2000);
        waited += 2;
    }
    LOG("quit: display thread %s after %d ms", g_display_exited ? "stopped" : "did NOT stop", waited);
    lib::log_flush();
}

void quit_deadline(int ms) {
    static int deadline_ms;
    deadline_ms = ms;
    pthread_t thread;
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setstacksize(&attr, 64 * 1024);
    if (pthread_create(&thread, &attr, [](void*) -> void* {
            sys_ppu_thread_t self;
            if (sysThreadGetId(&self) == 0) sysThreadSetPriority(self, g_main_priority > 2 ? g_main_priority - 2 : 0);
            usleep((useconds_t)deadline_ms * 1000);
            LOG("quit: still running after %d ms, in \"%s\": ending the process", deadline_ms, g_stage.load());
            lib::log_flush();
            stop_display_for_exit(400);
            sysProcessExit(0);
            return nullptr;
        }, nullptr) == 0)
        pthread_detach(thread);
    pthread_attr_destroy(&attr);
}

[[noreturn]] void exit_app() {
    lib::log_flush();
    sysProcessExit(0);
    for (;;) usleep(100000);
}

bool exit_requested() { return g_exit; }
bool system_overlay() { return g_overlay_menu || g_overlay_draw; }
int animation_interval_ms() { return g_rsx_renderer ? (int)ps3video::vblank_ms : 250; }

namespace {


struct ShotPlan {
    std::string name;
    int count = 0, taken = 0, interval_ms = 0;
    uint64_t next = 0;
};
ShotPlan g_shots;

void read_shot_request(uint64_t now) {
    const std::string request = data_root() + "/shot_req.txt";
    if (!lib::file_exists(request)) return;
    std::string text;
    lib::read_file(request, text, 4096);
    lib::remove_file(request);
    char name[64] = {0};
    int count = 1, interval = 1000;
    if (sscanf(text.c_str(), "%63s %d %d", name, &count, &interval) < 1) return;
    g_shots.name = lib::safe_file_name(name);
    g_shots.count = count < 1 ? 1 : (count > 99 ? 99 : count);
    g_shots.interval_ms = interval < 100 ? 100 : interval;
    g_shots.taken = 0;
    g_shots.next = now;
    LOG("screenshot: %d of \"%s\" asked for", g_shots.count, g_shots.name.c_str());
}

std::string capture_half(const u32* pixels) {
    const u32 w = ps3video::display_width / 2, h = ps3video::display_height / 2;
    const u32 row = (w * 3 + 3) & ~3u;
    std::string bmp(54 + (size_t)row * h, '\0');
    auto put16 = [&](size_t at, u32 v) { bmp[at] = (char)(v & 0xFF); bmp[at + 1] = (char)(v >> 8); };
    auto put32 = [&](size_t at, u32 v) { put16(at, v & 0xFFFF); put16(at + 2, v >> 16); };
    bmp[0] = 'B';
    bmp[1] = 'M';
    put32(2, (u32)bmp.size());
    put32(10, 54);
    put32(14, 40);
    put32(18, w);
    put32(22, h);
    put16(26, 1);
    put16(28, 24);
    put32(34, (u32)(row * h));
    const u32 stride = ps3video::color_pitch / 4;
    for (u32 y = 0; y < h; ++y) {
        const u32* src = pixels + (size_t)(y * 2) * stride;
        char* dst = &bmp[54 + (size_t)(h - 1 - y) * row];
        for (u32 x = 0; x < w; ++x) {
            const u32 p = src[x * 2];
            dst[x * 3] = (char)(p & 0xFF);
            dst[x * 3 + 1] = (char)((p >> 8) & 0xFF);
            dst[x * 3 + 2] = (char)((p >> 16) & 0xFF);
        }
    }
    return bmp;
}

void read_flip_fault() {
    for (const auto& [name, fault] : {std::pair<const char*, ps3video::FlipFault>{"flip_fault_drop", ps3video::kFlipFaultDrop},
                                      {"flip_fault_fail", ps3video::kFlipFaultFail}}) {
        const std::string request = data_root() + "/" + name;
        if (!lib::file_exists(request)) continue;
        lib::remove_file(request);
        ps3video::inject_flip_fault(fault);
        LOG("display: debug %s for the next flip", name);
        return;
    }
}

void* display_main(void*) {
    sys_ppu_thread_t self;
    if (sysThreadGetId(&self) == 0) {
        const s32 priority = g_main_priority > 1 ? g_main_priority - 1 : g_main_priority;
        const s32 set = sysThreadSetPriority(self, priority);
        LOG("threads: display priority %d (0x%08x)", (int)priority, (unsigned)set);
    }
    uint64_t flips = 0, waiting_since = 0, longest_wait = 0, next_report = now_ms() + 10000;
    uint64_t next_shot_check = 0, total_flips = 0, rested = 0;
    uint64_t next_second = now_ms() + 1000;
    u32 flips_second = 0;
    bool stall_reported = false;
    uint64_t held_next = 1000, flip_failures = 0;
    uint64_t loop_end = now_ms();
    auto timed = [](const char* what, uint64_t since) {
        const uint64_t took = now_ms() - since;
        if (took >= 100) LOG("display: %s took %llu ms", what, (unsigned long long)took);
    };
    while (g_display_running) {
        const uint64_t loop_start = now_ms();
        if (loop_start - loop_end >= 100)
            LOG("display: the display thread did not run for %llu ms (main thread in \"%s\")",
                (unsigned long long)(loop_start - loop_end), g_stage.load());
        display_step("the system's events (cellSysutilCheckCallback)");
        cellSysutilCheckCallback();
        timed("the system's events", loop_start);
        const uint64_t pads_start = now_ms();
        display_step("reading the pads");
        poll_pads();
        timed("reading the pads", pads_start);
        const uint64_t now = now_ms();
        if (now >= next_shot_check && lib::log_debug() && g_display_running) {
            next_shot_check = now + 1000;
            display_step("screenshot request (disk)");
            read_shot_request(now);
            read_flip_fault();
        }
        std::string shot, shot_path;
        const uint64_t lock_start = now_ms();
        display_step("waiting for the display lock");
        {
            std::lock_guard<std::mutex> l(g_display_lock);
            timed("waiting for present() to finish copying", lock_start);
            display_step("flip status");
            const bool nothing_new = g_display_resting && !g_exit && !system_overlay() && g_rsx_renderer && total_flips > 0 &&
                                     g_shots.taken >= g_shots.count && !rsx_renderer::list_waiting();
            if (nothing_new) {
                ++rested;
            } else if (ps3video::flip_done()) {
                if (g_shots.taken < g_shots.count && now >= g_shots.next && total_flips > 0) {
                    display_step("debug screenshot (the PPU reads RSX memory: slow)");
                    shot = capture_half(ps3video::color_buffer[ps3video::current ^ 1]);
                    ++g_shots.taken;
                    char suffix[16] = "";
                    if (g_shots.count > 1) snprintf(suffix, sizeof suffix, "-%02d", g_shots.taken);
                    shot_path = data_root() + "/shots/" + g_shots.name + suffix + ".bmp";
                    g_shots.next = now + (uint64_t)g_shots.interval_ms;
                }
                ++total_flips;
                display_step("RSX: copy, draw and flip");
                g_display_in_rsx = true;
                if (g_rsx_renderer) {
                    if (g_display_running) rsx_renderer::draw();
                } else {
                    ps3video::copy_frame_to(ps3video::current);
                }
                if (waiting_since) {
                    const uint64_t waited = now - waiting_since;
                    if (waited > longest_wait) longest_wait = waited;
                    if (stall_reported) LOG("display: flip completed after %llu ms", (unsigned long long)waited);
                }
                stall_reported = false;
                const bool flipped = ps3video::flip();
                g_display_in_rsx = false;
                if (flipped) {
                    waiting_since = now;
                    held_next = 1000;
                    ++flips;
                    ++flips_second;
                } else if (flip_failures++ < 20 || flip_failures % 600 == 0) {
                    LOG("display: gcmSetFlip failed 0x%08x (%llu so far); no flip queued, the frame is flipped again",
                        (unsigned)ps3video::last_flip_error(), (unsigned long long)flip_failures);
                }
            } else {
                const uint64_t held = now - waiting_since;
                if (!stall_reported && held > 250) {
                    stall_reported = true;
                    LOG("display: a flip has been held for %llu ms (overlay %d/%d)", (unsigned long long)held,
                        (int)g_overlay_menu.load(), (int)g_overlay_draw.load());
                }
                if (held >= held_next) {
                    const ps3video::HeldFlip h = ps3video::held_flip();
                    const rsx_renderer::Queue q = g_rsx_renderer ? rsx_renderer::queue() : rsx_renderer::Queue{};
                    LOG("display: flip held %llu ms: flip status 0x%x, %llu vblanks since the flip, %s, video state %u; "
                        "RSX %s (GET 0x%08x PUT 0x%08x, frame %u, label %u)",
                        (unsigned long long)held, (unsigned)h.status, (unsigned long long)h.vblanks,
                        h.flipped_since ? "the system flipped since" : "no flip since", (unsigned)h.video_state,
                        q.idle() ? "idle" : "busy", (unsigned)q.get, (unsigned)q.put, (unsigned)q.frame, (unsigned)q.label);
                    lib::log_flush();
                    held_next = held_next < 5000 ? 5000 : held_next + 30000;
                }
            }
        }
        if (!shot.empty()) {
            lib::make_dirs(data_root() + "/shots");
            const bool saved = lib::write_file_atomic(shot_path, shot);
            LOG("screenshot: %s %s", shot_path.c_str(), saved ? "saved" : "could not be written");
        }
        if (g_rsx_renderer) rsx_renderer::poll();
        if (g_rsx_renderer && now >= next_second) {
            display_step("RSX renderer: once a second");
            rsx_renderer::tick_second(flips_second);
            flips_second = 0;
            next_second = now + 1000;
        }
        if (now >= next_report) {
            LOG("display: %llu flips in 10 s, longest %llu ms%s%s; %s", (unsigned long long)flips,
                (unsigned long long)longest_wait, system_overlay() ? " (system menu up)" : "",
                rested ? ", resting (nothing new to draw)" : "", memory_report().c_str());
            flips = 0;
            rested = 0;
            longest_wait = 0;
            next_report = now + 10000;
        }
        loop_end = now_ms();
        display_step(kDisplayResting);
        usleep(1000);
        loop_end = now_ms();
    }
    display_step("RSX renderer: shutting down");
    if (g_rsx_renderer) {
        g_display_in_rsx = true;
        rsx_renderer::shutdown();
        g_display_in_rsx = false;
    }
    display_step(kDisplayResting);
    g_display_exited = true;
    return nullptr;
}

}

void idle_frame() {
    mark("idle");
}

void set_display_resting(bool resting) {
    if (g_display_resting.exchange(resting) != resting)
        LOG("display: %s", resting ? "resting: the RSX draws and flips only when a new frame comes"
                                   : "drawing every vblank again");
}

namespace {
void start_display_thread() {
    g_display_running = true;
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setstacksize(&attr, 128 * 1024);
    if (pthread_create(&g_display_thread, &attr, display_main, nullptr) != 0) {
        g_display_running = false;
        LOG("video: the display thread could not start");
    }
    pthread_attr_destroy(&attr);
}
}

bool full_resolution() { return lib::file_exists(lib::join_path(data_root(), kFullResolutionFile)); }

bool video_start(int preferred) {
    (void)preferred;
    if (!g_video) {
        g_host_memory = memalign(1024 * 1024, ps3video::kHostSize);
        const bool want_rsx = !lib::file_exists(lib::join_path(data_root(), kRendererCpuFile));
        const u32 max_height = want_rsx || full_resolution() ? 0 : 720;
        if (!g_host_memory || !ps3video::init(g_host_memory, ps3video::kHostSize, max_height, !want_rsx)) return false;
        g_video = true;
        if (want_rsx) {
            constexpr u32 kStart = 2 * 1024 * 1024;
            const bool shape_program = lib::file_exists(lib::join_path(data_root(), kGpuShapeProgramFile));
            g_rsx_renderer = rsx_renderer::init((char*)g_host_memory + kStart, ps3video::kHostSize - kStart, shape_program);
            if (g_rsx_renderer && lib::file_exists(lib::join_path(data_root(), kGpuLayersOnlyFile))) {
                rsx_renderer::link()->set_layers_only(true);
                LOG("video: text drawn into layers (data/gpu_layers_only)");
            }
            if (!g_rsx_renderer && !ps3video::make_frame_buffer(720)) return false;
        }
        LOG("video: %s renderer%s", g_rsx_renderer ? "RSX" : "CPU",
            g_rsx_renderer ? "" : want_rsx ? " (the RSX renderer could not start)" : " (data/renderer_cpu)");
        start_display_thread();
    }
    if (!g_rsx_renderer) g_canvas.assign((size_t)ps3video::frame_width * ps3video::frame_height, 0xFF000000);
    gfx::set_render_scale((float)ps3video::frame_height / kHeight);
    return true;
}

int frame_width() { return (int)ps3video::frame_width; }
int frame_height() { return (int)ps3video::frame_height; }
uint32_t* canvas() { return g_canvas.data(); }

gfx::GpuLink* gpu() { return g_rsx_renderer ? rsx_renderer::link() : nullptr; }

void submit() {
    gfx::GpuLink* link = gpu();
    if (!link) return;
    mark("submit:publish");
    link->publish();
    static uint64_t next_report = 0;
    if (now_ms() >= next_report) {
        if (next_report) {
            const gfx::GpuLink::Stats st = link->take_stats();
            LOG("rsx ui: %llu frames recorded in 10 s; layers %llu (%llu from the cache, %llu rasterised: %llu K "
                "pixels, %.1f ms), %llu plain fills, %llu pictures; %llu KB copied to staging; %llu left out (staging or budget); "
                "cache %llu layers, %llu MB; %llu direct quads (%.1f a list); atlas %llu uploads (%llu KB), %llu resets, %llu glyphs in layers; %llu shapes from %llu new sprites",
                (unsigned long long)st.frames, (unsigned long long)st.layers, (unsigned long long)st.hits,
                (unsigned long long)st.misses, (unsigned long long)(st.raster_px / 1000), st.raster_us / 1000.0,
                (unsigned long long)st.solids, (unsigned long long)st.pictures, (unsigned long long)(st.copied_bytes >> 10),
                (unsigned long long)st.owed, (unsigned long long)st.cached,
                (unsigned long long)(st.cached_bytes >> 20), (unsigned long long)st.direct,
                st.frames ? (double)st.direct / st.frames : 0.0, (unsigned long long)st.atlas_uploads,
                (unsigned long long)(st.atlas_bytes >> 10), (unsigned long long)st.atlas_resets,
                (unsigned long long)st.atlas_fallbacks, (unsigned long long)st.shapes,
                (unsigned long long)st.shape_sprites);
            if (link->shape_program())
                LOG("rsx ui: shape program (data/gpu_shape_program): %llu shape quads, %llu rounded pictures in 10 s; "
                    "%llu quads moved into an earlier batch",
                    (unsigned long long)st.shape_quads, (unsigned long long)st.rounded_pictures,
                    (unsigned long long)st.reordered);
            if (st.misses) LOG("rsx ui: costliest layers made: %s", link->take_miss_report().c_str());
        }
        next_report = now_ms() + 10000;
    }
    if (link->redraw_owed()) lib::request_redraw();
    mark("submit:pace");
    const uint64_t start = now_ms(), longest = 2 * ps3video::vblank_ms + 2;
    while (link->exchange().pending() && now_ms() - start < longest) usleep(1000);
    mark("submit:done");
}

void present() {
    if (!g_video) return;
    mark("present:pace");
    const uint64_t now = now_ms();
    const uint64_t since = now - g_last_present;
    usleep(since < 33 ? (useconds_t)(33 - since) * 1000 : 2000);
    g_last_present = now_ms();
    mark("present:lock");
    std::lock_guard<std::mutex> l(g_display_lock);
    mark("present:copy");
    u32* dst = ps3video::frame_buffer;
    const size_t row = (size_t)ps3video::frame_width * 4;
    if (ps3video::frame_pitch == row) {
        memcpy(dst, g_canvas.data(), row * ps3video::frame_height);
    } else {
        for (u32 y = 0; y < ps3video::frame_height; ++y)
            memcpy((char*)dst + (size_t)y * ps3video::frame_pitch, g_canvas.data() + (size_t)y * ps3video::frame_width, row);
    }
    mark("present:done");
}

namespace {
constexpr int kPadPorts = 7;
std::mutex g_pad_lock;
padData g_pad_last[kPadPorts];
u16 g_pad_down[kPadPorts][2];
}

namespace {
void poll_pads() {
    padInfo info;
    const bool info_ok = ioPadGetInfo(&info) == 0;
    for (int port = 0; port < kPadPorts; ++port) {
        if (!info_ok || !info.status[port]) {
            std::lock_guard<std::mutex> lock(g_pad_lock);
            g_pad_last[port].len = 0;
            continue;
        }
        padData data;
        if (ioPadGetData(port, &data) != 0 || data.len <= 0) continue;
        std::lock_guard<std::mutex> lock(g_pad_lock);
        g_pad_last[port] = data;
        g_pad_down[port][0] |= data.button[2];
        g_pad_down[port][1] |= data.button[3];
    }
}
}

Pad read_pad() {
    mark("pad:read");
    Pad pad;
    padData last[kPadPorts];
    bool connected = false;
    {
        std::lock_guard<std::mutex> lock(g_pad_lock);
        for (int port = 0; port < kPadPorts; ++port) {
            last[port] = g_pad_last[port];
            if (last[port].len <= 0) continue;
            connected = true;
            last[port].button[2] |= g_pad_down[port][0];
            last[port].button[3] |= g_pad_down[port][1];
            g_pad_down[port][0] = g_pad_down[port][1] = 0;
        }
    }
    constexpr int kPorts = kPadPorts;
    if (system_overlay()) {
        g_last_pad = Pad();
        return pad;
    }
    pad.connected = connected;
    if (!pad.connected) return pad;
    auto axis = [](bool analog, unsigned raw) {
        const int v = (int)raw - 128;
        return !analog || std::abs(v) < 64 ? 0 : v;
    };
    auto further = [](int a, int b) { return std::abs(b) > std::abs(a) ? b : a; };
    uint32_t b = 0;
    for (int port = 0; port < kPorts; ++port) {
        const padData& data = last[port];
        if (data.len <= 0) continue;
        if (data.BTN_UP) b |= kUp;
        if (data.BTN_DOWN) b |= kDown;
        if (data.BTN_LEFT) b |= kLeft;
        if (data.BTN_RIGHT) b |= kRight;
        if (data.BTN_L1) b |= kL1;
        if (data.BTN_R1) b |= kR1;
        if (data.BTN_L2) b |= kL2;
        if (data.BTN_R2) b |= kR2;
        if (data.BTN_L3) b |= kL3;
        if (data.BTN_R3) b |= kR3;
        if (data.BTN_START) b |= kStart;
        if (data.BTN_SELECT) b |= kSelect;
        if (data.BTN_TRIANGLE) b |= kTriangle;
        if (data.BTN_SQUARE) b |= kSquare;
        if (data.BTN_CROSS) b |= g_circle_enter ? kCircle : kCross;
        if (data.BTN_CIRCLE) b |= g_circle_enter ? kCross : kCircle;
        static bool logged[kPorts] = {};
        if (!logged[port]) {
            logged[port] = true;
            LOG("pad: port %d, sticks at first read L %u,%u R %u,%u", port, (unsigned)data.ANA_L_H,
                (unsigned)data.ANA_L_V, (unsigned)data.ANA_R_H, (unsigned)data.ANA_R_V);
        }
        const bool analog = data.ANA_L_H || data.ANA_L_V || data.ANA_R_H || data.ANA_R_V;
        pad.lx = further(pad.lx, axis(analog, data.ANA_L_H));
        pad.ly = further(pad.ly, axis(analog, data.ANA_L_V));
        pad.rx = further(pad.rx, axis(analog, data.ANA_R_H));
        pad.ry = further(pad.ry, axis(analog, data.ANA_R_V));
    }
    pad.buttons = b;
    g_last_pad = pad;
    return pad;
}


int utc_offset_seconds() {
    const int minutes = system_param(SYSUTIL_SYSTEMPARAM_ID_TIMEZONE, 0);
    const int summer = system_param(SYSUTIL_SYSTEMPARAM_ID_SUMMERTIME, 0);
    return minutes * 60 + (summer ? 3600 : 0);
}

bool clock_24h() { return system_param(SYSUTIL_SYSTEMPARAM_ID_TIME_FORMAT, 1) != 0; }

static const s64 g_clock_start = sysGetSystemTime();

uint64_t now_us() { return (uint64_t)(sysGetSystemTime() - g_clock_start); }

uint64_t now_ms() { return (uint64_t)((sysGetSystemTime() - g_clock_start) / 1000); }

void sleep_ms(int ms) {
    if (ms > 0) usleep((useconds_t)ms * 1000);
}


std::string data_root() { return PS3_GAME_DIR "/USRDIR/data"; }
std::string assets_root() { return PS3_GAME_DIR "/USRDIR/assets"; }

std::string system_language() {
    switch (system_param(SYSUTIL_SYSTEMPARAM_ID_LANG, SYSUTIL_LANG_ENGLISH_US)) {
        case SYSUTIL_LANG_JAPANESE: return "ja";
        case SYSUTIL_LANG_FRENCH: return "fr";
        case SYSUTIL_LANG_SPANISH: return "es";
        case SYSUTIL_LANG_GERMAN: return "de";
        case SYSUTIL_LANG_ITALIAN: return "it";
        case SYSUTIL_LANG_DUTCH: return "nl";
        case SYSUTIL_LANG_PORTUGUESE_PT: return "pt-PT";
        case SYSUTIL_LANG_PORTUGUESE_BR: return "pt-BR";
        case SYSUTIL_LANG_KOREAN: return "ko";
        case SYSUTIL_LANG_CHINESE_T: return "zh-Hant";
        case SYSUTIL_LANG_CHINESE_S: return "zh-Hans";
        case SYSUTIL_LANG_POLISH: return "pl";
        case SYSUTIL_LANG_RUSSIAN: return "ru";
        default: return "en";
    }
}

bool enable_usb_access() {
    lib::usb_ext::start();
    return true;
}
void install_crash_handler() {}

std::vector<std::string> usb_mount_points() {
    std::vector<std::string> slots;
    for (int i = 0; i < 8; ++i) {
        char path[16];
        snprintf(path, sizeof path, "/dev_usb%03d", i);
        slots.push_back(path);
    }
    for (const auto& volume : lib::usb_ext::volumes())
        if (volume.writable) slots.push_back(volume.root);
    return slots;
}

void background_thread_priority() {
    sys_ppu_thread_t self;
    if (sysThreadGetId(&self) == 0) sysThreadSetPriority(self, g_main_priority + 1);
}


namespace {
struct Lv2MemoryInfo {
    u32 total, available;
};
LV2_SYSCALL user_memory_size(Lv2MemoryInfo* info) {
    lv2syscall1(352, (u64)(uintptr_t)info);
    return_to_user_prog(s32);
}
}

namespace {
LV2_SYSCALL lv2_peek(u64 address) {
    lv2syscall1(6, address);
    return_to_user_prog(u64);
}
}

bool emulated() {
    static const bool answer = [] {
        const u64 value = lv2_peek(0x8000000000000000ULL);
        const bool no_such_call = (value & 0xFFFFFFFFULL) == 0x80010003ULL &&
                                  ((value >> 32) == 0 || (value >> 32) == 0xFFFFFFFFULL);
        LOG("system: memory read call answered 0x%016llx: %s", (unsigned long long)value,
            no_such_call ? "running in RPCS3" : "a console");
        return no_such_call;
    }();
    return answer;
}

void watch_heap() {
    const uint64_t in_use = (uint64_t)mallinfo().uordblks;
    g_heap_in_use = in_use;
    if (g_memory_reserve.load() || heap_room(in_use) < kRoomToRefillReserve) return;
    void* reserve = malloc(kReserveBytes);
    if (!reserve) return;
    void* none = nullptr;
    if (!g_memory_reserve.compare_exchange_strong(none, reserve)) {
        free(reserve);
        return;
    }
    std::set_new_handler(on_out_of_memory);
    LOG("memory: emergency reserve refilled (%s)", memory_report().c_str());
}

uint64_t free_memory_bytes() {
    const uint64_t sampled = g_heap_in_use.load();
    return heap_room(sampled ? sampled : (uint64_t)mallinfo().uordblks);
}

std::string memory_report() {
    const struct mallinfo heap = mallinfo();
    const std::string pool = "heap " + std::to_string((uint64_t)heap.uordblks / (1024 * 1024)) + " MB in use, " +
                             std::to_string((uint64_t)heap.arena / (1024 * 1024)) + " MB of " +
                             std::to_string(kHeapBytes / (1024 * 1024)) + " MB taken";
    Lv2MemoryInfo info{0, 0};
    if (user_memory_size(&info) != 0) return "free memory unknown; " + pool;
    return "free memory " + std::to_string(info.available / (1024 * 1024)) + " MB of " +
           std::to_string(info.total / (1024 * 1024)) + " MB; " + pool;
}

namespace {
std::mutex g_fs_module_lock;
int g_fs_module = -1;
bool fs_module_loaded() {
    std::lock_guard<std::mutex> lock(g_fs_module_lock);
    if (g_fs_module < 0) g_fs_module = sysModuleLoad(SYSMODULE_FS) == 0 ? 1 : 0;
    return g_fs_module == 1;
}
bool ps3_file_size(const std::string& path, uint64_t& bytes) {
    sysFSStat st;
    memset(&st, 0, sizeof st);
    if (sysLv2FsStat(path.c_str(), &st) != 0) return false;
    if ((st.st_mode & S_IFMT) == S_IFDIR) return false;
    bytes = st.st_size;
    return true;
}

bool ps3_seek(FILE* f, uint64_t at) {
    bool handled = false;
    const bool ok = lib::usb_ext::seek(f, at, handled);
    if (handled) return ok;
    if (fileno(f) < 0) return false;
    if ((f->_flags & __SWR) && fflush(f) != 0) return false;
    fpurge(f);
    f->_flags &= ~(__SOFF | __SEOF);
    u64 pos = 0;
    return sysLv2FsLSeek64(fileno(f), at, SEEK_SET, &pos) == 0 && pos == at;
}

bool ps3_tell(FILE* f, uint64_t& at) {
    u64 pos = 0;
    if (fileno(f) >= 0 && sysLv2FsLSeek64(fileno(f), 0, SEEK_CUR, &pos) == 0) {
        if (f->_flags & __SWR) at = pos + (uint64_t)(f->_p - f->_bf._base);
        else at = pos - (uint64_t)(f->_r > 0 ? f->_r : 0);
        return true;
    }
    const off_t here = ftello(f);
    if (here < 0) return false;
    at = (uint64_t)here;
    return true;
}

bool ps3_resize(const std::string& path, uint64_t size) { return sysLv2FsTruncate(path.c_str(), size) == 0; }

bool ps3_free_space(const std::string& path, uint64_t& bytes) {
    bytes = 0;
    if (!fs_module_loaded()) return false;
    const size_t slash = path.find('/', 1);
    const std::string mount = slash == std::string::npos ? path : path.substr(0, slash);
    u32 block = 0;
    u64 blocks = 0;
    if ((sysFsGetFreeSize(mount.c_str(), &block, &blocks) != 0 || block == 0) &&
        (sysFsGetFreeSize(path.c_str(), &block, &blocks) != 0 || block == 0))
        return false;
    bytes = (uint64_t)block * blocks;
    return true;
}
}

pal::Limits limits() {
    pal::Limits l;
    l.image_budget_bytes = 40ull * 1024 * 1024;
    l.image_budget_hd_bytes = 28ull * 1024 * 1024;
    l.image_max_entries = 400;
    l.image_loads = 3;
    l.image_disk_jobs = 1;
    l.cover_warm_threads = 1;
    l.cover_warm_batch = 6;
    l.cover_warm_pause_ms = 3000;
    l.cover_decode_px = 420;
    l.cover_cached_px = 420;
    l.catalog_budget_bytes = 40ull * 1024 * 1024;
    l.json_list_max_bytes = 4ull * 1024 * 1024;
    l.max_decode_pixels = 4 * 1000 * 1000;
    l.picture_max_bytes = 8ull * 1024 * 1024;
    return l;
}

}

lib::FsPolicy fs_policy() {
    lib::FsPolicy p;
    p.rename_replaces = false;
    p.fsync_reliable = false;
    p.stat_reliable = false;
    p.free_space = ps3_free_space;
    p.file_size = ps3_file_size;
    p.seek = ps3_seek;
    p.tell = ps3_tell;
    p.resize = ps3_resize;
    return p;
}

lib::LogPolicy log_policy() {
    lib::LogPolicy p;
    p.buffered_writer = true;
    p.writer_thread_start = background_thread_priority;
    p.narrow_length_modifiers = true;
    return p;
}

namespace {

class Ps3Clock final : public pal::Clock {
public:
    uint64_t now_us() override { return platform::now_us(); }
    void sleep_ms(int ms) override { platform::sleep_ms(ms); }
};

class Ps3System final : public pal::System {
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
    bool emulated() override { return platform::emulated(); }
};

class Ps3Storage final : public pal::Storage {
public:
    std::string data_root() override { return platform::data_root(); }
    std::string assets_root() override { return platform::assets_root(); }
    std::string system_fonts_root() override { return "/dev_flash/data/font"; }
    std::vector<std::string> removable_roots() override { return platform::usb_mount_points(); }
    bool enable_removable() override { return platform::enable_usb_access(); }
};

class Ps3Threads final : public pal::Threads {
public:
    void set_background_priority() override { platform::background_thread_priority(); }
};

class Ps3Memory final : public pal::Memory {
public:
    uint64_t free_bytes() override { return platform::free_memory_bytes(); }
};

LV2_SYSCALL lv2_temperature(u64 sensor, u32* raw) {
    lv2syscall2(383, sensor, (u64)(uintptr_t)raw);
    return_to_user_prog(s32);
}

LV2_SYSCALL lv2_fan_policy(u8* state, u8* mode, u8* speed, u8* duty) {
    lv2syscall5(409, 0, (u64)(uintptr_t)state, (u64)(uintptr_t)mode, (u64)(uintptr_t)speed, (u64)(uintptr_t)duty);
    return_to_user_prog(s32);
}

int temperature_c(u64 sensor) {
    u32 raw = 0;
    if (lv2_temperature(sensor, &raw) != 0) return -1;
    const int c = (int)(raw >> 24);
    return c > 0 && c < 120 ? c : -1;
}

class Ps3Sensors final : public pal::Sensors {
public:
    pal::Vitals read() override {
        pal::Vitals v;
        if (!platform::emulated()) {
            v.cpu_c = temperature_c(0);
            v.rsx_c = temperature_c(1);
            u8 state = 0, mode = 0, speed = 0, duty = 0;
            if (lv2_fan_policy(&state, &mode, &speed, &duty) == 0) v.fan_percent = speed * 100 / 255;
        }
        union net_ctl_info info;
        memset(&info, 0, sizeof info);
        if (netCtlGetInfo(NET_CTL_INFO_LINK, &info) != 0) return v;
        if (info.link != NET_CTL_LINK_CONNECTED) {
            v.link = pal::Link::Offline;
            return v;
        }
        memset(&info, 0, sizeof info);
        if (netCtlGetInfo(NET_CTL_INFO_DEVICE, &info) != 0) return v;
        if (info.device != NET_CTL_DEVICE_WIRELESS) {
            v.link = pal::Link::Wired;
            return v;
        }
        v.link = pal::Link::Wireless;
        memset(&info, 0, sizeof info);
        if (netCtlGetInfo(NET_CTL_INFO_RSSI, &info) == 0 && info.rssi <= 100) v.signal_percent = info.rssi;
        return v;
    }
};

class Ps3Input final : public pal::Input {
public:
    pal::Pad read() override { return platform::read_pad(); }
    const pal::ButtonLabels& labels() override { return labels_; }

private:
    pal::ButtonLabels labels_;
};

class Ps3Presenter final : public gfx::FramePresenter {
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
    void set_resting(bool resting) override { platform::set_display_resting(resting); }
};

class Ps3Display final : public pal::Display {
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
    bool offers_resolution_choice() override {
        return platform::gpu() == nullptr;
    }
    bool full_resolution() override { return platform::full_resolution(); }
    void set_full_resolution(bool full) override {
        const std::string marker = lib::join_path(platform::data_root(), kFullResolutionFile);
        if (full) lib::write_file_atomic(marker, "1\n");
        else lib::remove_file(marker);
        LOG("settings: resolution %s after a restart", full ? "1080p" : "720p");
    }

private:
    Ps3Presenter presenter_;
    std::unique_ptr<gfx::FrameSink> sink_;
};

Ps3Clock g_clock_service;
Ps3System g_system_service;
Ps3Storage g_storage_service;
Ps3Threads g_threads_service;
Ps3Memory g_memory_service;
Ps3Sensors g_sensors_service;
Ps3Display g_display_service;
Ps3Input g_input_service;
pal::Limits g_limits_service;

}

pal::AudioOut& ps3_audio();

pal::Services services() {
    pal::Services s;
    s.clock = &g_clock_service;
    s.system = &g_system_service;
    s.storage = &g_storage_service;
    s.threads = &g_threads_service;
    s.memory = &g_memory_service;
    s.sensors = &g_sensors_service;
    s.display = &g_display_service;
    s.input = &g_input_service;
    s.audio = &ps3_audio();
    g_limits_service = limits();
    s.limits = &g_limits_service;
    return s;
}

}

namespace platform {

void request_remote_exit() {
    g_exit = true;
    lib::request_redraw();
}

}
