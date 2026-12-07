#include "platform/sdl/sdl.h"

#define SDL_MAIN_HANDLED
#include <SDL.h>

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <algorithm>
#include <memory>
#include <vector>

#include "core/fs.h"
#include "core/log.h"
#include "core/redraw.h"
#include "gfx/canvas.h"
#include "gfx/frame_sink.h"
#include "gfx/gpu.h"
#include "miniz.h"
#include "pal/services.h"
#include "platform/sdl/gpu_sdl.h"
#include "platform/sdl/letterbox.h"

namespace platform {

namespace {

const char* const kTitle = "PKG Manager";

SDL_Window* g_window = nullptr;
SDL_Renderer* g_renderer = nullptr;
SDL_Texture* g_texture = nullptr;
gfx::GpuLink* g_link = nullptr;
std::vector<uint32_t> g_pixels;
int g_frame_w = pal::kWidth, g_frame_h = pal::kHeight;
bool g_have_frame = false;
std::string g_shot_path;
bool g_shot_window = false;

bool like_the_console() {
    static const bool console = getenv("PKGM_CONSOLE_LIMITS") != nullptr;
    return console;
}

int console_vblank_ms() {
    static const int ms = [] {
        const char* e = getenv("PKGM_VBLANK_MS");
        const int v = e ? atoi(e) : 0;
        return v > 0 && v <= 100 ? v : 16;
    }();
    return ms;
}

void wait_for_console_vblank() {
    static const double period = console_vblank_ms() == 16 ? 1000.0 / 60 : console_vblank_ms();
    static const Uint64 frequency = SDL_GetPerformanceFrequency();
    static const Uint64 epoch = SDL_GetPerformanceCounter();
    const double now_ms = (double)(SDL_GetPerformanceCounter() - epoch) * 1000.0 / (double)frequency;
    const double next = (floor(now_ms / period) + 1) * period;
    const Uint32 wait = (Uint32)(next - now_ms);
    if (wait > 0) SDL_Delay(wait);
}

void pace_like_the_console() {
    static uint64_t last = 0;
    if (!like_the_console()) return;
    const uint64_t since = SDL_GetTicks64() - last;
    if (last && since < 33) SDL_Delay((Uint32)(33 - since));
    last = SDL_GetTicks64();
}

bool save_png(const std::string& path, const uint32_t* px, int w, int h, int pitch_px) {
    std::vector<uint8_t> rgb((size_t)w * h * 3);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const uint32_t p = px[(size_t)y * pitch_px + x];
            uint8_t* o = &rgb[((size_t)y * w + x) * 3];
            o[0] = (uint8_t)(p >> 16);
            o[1] = (uint8_t)(p >> 8);
            o[2] = (uint8_t)p;
        }
    size_t size = 0;
    void* png = tdefl_write_image_to_png_file_in_memory_ex(rgb.data(), w, h, 3, &size, 6, MZ_FALSE);
    if (!png) return false;
    FILE* f = fopen(path.c_str(), "wb");
    const bool ok = f && fwrite(png, 1, size, f) == size;
    if (f) fclose(f);
    mz_free(png);
    return ok;
}

bool save_window_png(const std::string& path) {
    int w = 0, h = 0;
    if (SDL_GetRendererOutputSize(g_renderer, &w, &h) != 0 || w <= 0 || h <= 0) return false;
    std::vector<uint32_t> px((size_t)w * h);
    const bool read = SDL_RenderReadPixels(g_renderer, nullptr, SDL_PIXELFORMAT_ARGB8888, px.data(), w * 4) == 0;
    if (!read) LOG("screenshot: the window cannot be read back: %s", SDL_GetError());
    return read && save_png(path, px.data(), w, h, w);
}

void draw_frame() {
    SDL_SetRenderDrawColor(g_renderer, 0, 0, 0, 255);
    SDL_RenderClear(g_renderer);
    int ow = 0, oh = 0;
    SDL_GetRendererOutputSize(g_renderer, &ow, &oh);
    const sdl::Box b = sdl::letterbox(ow, oh, g_frame_w, g_frame_h);
    const SDL_Rect dst{b.x, b.y, b.w, b.h};
    SDL_RenderCopy(g_renderer, g_texture, nullptr, &dst);
}

void save_frame_shot() {
    bool ok;
    if (g_link) {
        std::vector<uint32_t> px((size_t)g_frame_w * g_frame_h);
        ok = sdl::gpu::read_target(g_texture, g_frame_w, g_frame_h, px.data()) &&
             save_png(g_shot_path, px.data(), g_frame_w, g_frame_h, g_frame_w);
    } else {
        ok = save_png(g_shot_path, g_pixels.data(), g_frame_w, g_frame_h, g_frame_w);
    }
    LOG(ok ? "screenshot %s" : "screenshot FAILED %s", g_shot_path.c_str());
    g_shot_path.clear();
}

void present() {
    g_have_frame = true;
    draw_frame();
    if (!g_shot_path.empty() && g_shot_window) {
        LOG(save_window_png(g_shot_path) ? "screenshot %s (window)" : "screenshot FAILED %s (window)",
            g_shot_path.c_str());
        g_shot_path.clear();
        draw_frame();
    }
    SDL_RenderPresent(g_renderer);
}

class Presenter final : public gfx::FramePresenter {
public:
    int pixel_width() const override { return g_frame_w; }
    int pixel_height() const override { return g_frame_h; }
    uint32_t* pixels() override { return g_link ? nullptr : g_pixels.data(); }
    void show() override {
        if (g_link) {
            g_link->publish();
            sdl::gpu::render(g_texture);
            if (g_link->redraw_owed()) lib::request_redraw();
        } else {
            SDL_UpdateTexture(g_texture, nullptr, g_pixels.data(), g_frame_w * 4);
        }
        if (!g_shot_path.empty() && !g_shot_window) save_frame_shot();
        if (!g_link) pace_like_the_console();
        else if (like_the_console()) wait_for_console_vblank();
        present();
    }
    int animation_interval_ms() const override { return g_link && like_the_console() ? console_vblank_ms() : 0; }
    void idle() override {
        if (g_link && g_have_frame && sdl::gpu::catch_up(g_texture)) present();
    }
};

bool choose_gpu(SDL_Renderer* renderer) {
    const char* e = getenv("PKGM_RENDERER");
    const std::string want = e ? e : "auto";
    SDL_RendererInfo info{};
    SDL_GetRendererInfo(renderer, &info);
    const bool accelerated = (info.flags & SDL_RENDERER_ACCELERATED) != 0;
    std::string why;
    const bool can = (want == "gpu" || (want != "cpu" && accelerated)) && sdl::gpu::supported(renderer, why);
    bool gpu;
    if (want == "cpu") {
        gpu = false;
        LOG("video: frames drawn by the CPU (PKGM_RENDERER=cpu)");
    } else if (want == "gpu") {
        gpu = can;
        if (can) LOG("video: frames drawn by the GPU (PKGM_RENDERER=gpu)");
        else LOG("video: PKGM_RENDERER=gpu, but the %s renderer cannot: %s; the CPU draws", info.name, why.c_str());
    } else {
        gpu = can && accelerated;
        if (gpu)
            LOG("video: frames drawn by the GPU (%s renderer)", info.name);
        else if (!accelerated)
            LOG("video: frames drawn by the CPU: the %s renderer is not accelerated (PKGM_RENDERER=gpu to try)",
                info.name);
        else
            LOG("video: frames drawn by the CPU: the %s renderer cannot draw them: %s", info.name, why.c_str());
    }
    return gpu;
}

int frame_lines(int preferred) {
    const char* e = getenv("PKGM_RESOLUTION");
    const int h = preferred ? preferred : e ? atoi(e) : 1080;
    return h <= 720 ? 720 : h >= 2160 ? 2160 : 1080;
}

enum class LayoutMode { Auto, Tv, Compact };
LayoutMode layout_mode() {
    const char* e = getenv("PKGM_PROFILE");
    if (e && !strcmp(e, "tv")) return LayoutMode::Tv;
    if (e && !strcmp(e, "compact")) return LayoutMode::Compact;
    return LayoutMode::Auto;
}
pal::Layout g_layout = pal::Layout::Tv;
int g_preferred_lines = 0;

pal::Layout layout_for_window() {
    switch (layout_mode()) {
    case LayoutMode::Tv: return pal::Layout::Tv;
    case LayoutMode::Compact: return pal::Layout::Compact;
    default: break;
    }
    int w = 0, h = 0;
    if (g_window) SDL_GetWindowSize(g_window, &w, &h);
    return w > 0 && h > 0 && (h < 600 || w < 1000) ? pal::Layout::Compact : pal::Layout::Tv;
}

int frame_lines_for(pal::Layout layout) {
    if (layout != pal::Layout::Compact) return frame_lines(g_preferred_lines);
    int ow = 0, oh = 0;
    if (!g_renderer || SDL_GetRendererOutputSize(g_renderer, &ow, &oh) != 0 || ow <= 0 || oh <= 0) return 720;
    return std::max(270, std::min(2160, std::min(oh, ow * 9 / 16)));
}

void first_window_size(int& w, int& h) {
    w = 1280;
    h = 720;
    if (const char* e = getenv("PKGM_WINDOW")) {
        int ew = 0, eh = 0;
        if (sscanf(e, "%dx%d", &ew, &eh) == 2 && ew >= 320 && eh >= 180) {
            w = ew;
            h = eh;
            return;
        }
    }
    SDL_Rect usable;
    if (SDL_GetDisplayUsableBounds(0, &usable) == 0 && usable.w > 0 && usable.h > 0) {
        w = std::min(usable.w * 2 / 3, usable.h * 2 / 3 * 16 / 9);
        h = w * 9 / 16;
    }
}

class Display final : public pal::Display {
public:
    bool start(int preferred_height) override {
        g_preferred_lines = preferred_height;
        if (!g_window) {
            int w = 0, h = 0;
            first_window_size(w, h);
            g_window = SDL_CreateWindow(kTitle, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, w, h,
                                        SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI);
            if (!g_window) {
                LOG("video: no window: %s", SDL_GetError());
                return false;
            }
            SDL_SetWindowMinimumSize(g_window, 320, 180);
            const char* vsync = getenv("PKGM_VSYNC");
            const Uint32 sync = vsync && !strcmp(vsync, "0") ? 0 : SDL_RENDERER_PRESENTVSYNC;
            g_renderer = SDL_CreateRenderer(g_window, -1, SDL_RENDERER_ACCELERATED | sync);
            if (!g_renderer) g_renderer = SDL_CreateRenderer(g_window, -1, SDL_RENDERER_SOFTWARE);
            if (!g_renderer) {
                LOG("video: no renderer: %s", SDL_GetError());
                return false;
            }
            if (choose_gpu(g_renderer)) g_link = sdl::gpu::start(g_renderer);
            if (g_link && lib::file_exists(lib::join_path(pal::storage().data_root(), "gpu_layers_only"))) {
                g_link->set_layers_only(true);
                LOG("video: text drawn into layers (data/gpu_layers_only)");
            }
        }
        return configure(layout_for_window());
    }

    void resized() {
        if (!g_window || !g_renderer) return;
        const pal::Layout layout = layout_for_window();
        if (layout == g_layout && frame_lines_for(layout) == g_frame_h) return;
        if (configure(layout)) lib::request_redraw();
    }

    void reset(bool device) {
        if (!g_renderer) return;
        LOG("video: the renderer was reset (%s)", device ? "device: every texture" : "render targets");
        if (device) {
            if (g_link) sdl::gpu::device_reset();
            configure(g_layout);
        } else if (g_link && g_have_frame) {
            sdl::gpu::render_again(g_texture);
            present();
        }
        lib::request_redraw();
    }

    gfx::FrameSink& sink() override { return *sink_; }
    bool offers_resolution_choice() override { return false; }
    bool full_resolution() override { return true; }
    void set_full_resolution(bool) override {}
    pal::ScreenKind screen() override {
        pal::ScreenKind kind;
        kind.layout = g_layout;
        kind.pointer = true;
        kind.touch = sdl::touch_seen();
        return kind;
    }

private:
    bool configure(pal::Layout layout) {
        g_layout = layout;
        g_frame_h = frame_lines_for(layout);
        g_frame_w = g_frame_h * 16 / 9;
        if (g_link) std::vector<uint32_t>().swap(g_pixels);
        else g_pixels.assign((size_t)g_frame_w * g_frame_h, 0xFF000000);
        g_have_frame = false;
        const int lw = pal::layout_width(layout), lh = pal::layout_height(layout);
        gfx::set_render_scale((float)g_frame_h / lh);
        if (g_texture) SDL_DestroyTexture(g_texture);
        g_texture = SDL_CreateTexture(g_renderer, SDL_PIXELFORMAT_ARGB8888,
                                      g_link ? SDL_TEXTUREACCESS_TARGET : SDL_TEXTUREACCESS_STREAMING, g_frame_w,
                                      g_frame_h);
        if (!g_texture) {
            LOG("video: no texture: %s", SDL_GetError());
            return false;
        }
        if (g_link) {
            SDL_SetRenderTarget(g_renderer, g_texture);
            SDL_SetRenderDrawColor(g_renderer, 0, 0, 0, 255);
            SDL_RenderClear(g_renderer);
            SDL_SetRenderTarget(g_renderer, nullptr);
        }
        SDL_SetTextureBlendMode(g_texture, SDL_BLENDMODE_NONE);
        if (g_link) sink_.reset(new gfx::HybridSink(presenter_, *g_link, lw, lh));
        else sink_.reset(new gfx::SoftwareSink(presenter_, lw, lh));
        SDL_RendererInfo info{};
        SDL_GetRendererInfo(g_renderer, &info);
        int ww = 0, wh = 0, ow = 0, oh = 0;
        SDL_GetWindowSize(g_window, &ww, &wh);
        SDL_GetRendererOutputSize(g_renderer, &ow, &oh);
        LOG("video: %dx%d frame in a %dx%d window (%dx%d pixels), %s layout (%dx%d logical), SDL renderer %s%s, "
            "drawn by the %s",
            g_frame_w, g_frame_h, ww, wh, ow, oh, layout == pal::Layout::Compact ? "compact" : "TV", lw, lh,
            info.name ? info.name : "?", info.flags & SDL_RENDERER_PRESENTVSYNC ? ", vsync" : "",
            g_link ? "GPU" : "CPU");
        return true;
    }

    Presenter presenter_;
    std::unique_ptr<gfx::FrameSink> sink_;
};

Display g_display;
std::string g_title_suffix;

}

pal::Display& sdl_display() { return g_display; }

namespace sdl {

void window_resized() { g_display.resized(); }
void renderer_reset(bool device) { g_display.reset(device); }

int frame_width() { return g_frame_w; }
int frame_height() { return g_frame_h; }

bool window_to_logical(float x, float y, int& lx, int& ly) {
    if (!g_window || !g_renderer) return false;
    int ww = 0, wh = 0, ow = 0, oh = 0;
    SDL_GetWindowSize(g_window, &ww, &wh);
    if (SDL_GetRendererOutputSize(g_renderer, &ow, &oh) != 0) return false;
    sdl::window_to_logical(x, y, ww, wh, ow, oh, g_frame_w, g_frame_h, pal::layout_width(g_layout),
                           pal::layout_height(g_layout), lx, ly);
    return true;
}

void show_again() {
    if (!g_renderer || !g_have_frame) return;
    draw_frame();
    SDL_RenderPresent(g_renderer);
}

void request_shot(const std::string& path, bool window) {
    g_shot_path = path;
    g_shot_window = window;
}
bool shot_pending() { return !g_shot_path.empty(); }

void set_title_suffix(const std::string& suffix) {
    if (!g_window || suffix == g_title_suffix) return;
    g_title_suffix = suffix;
    SDL_SetWindowTitle(g_window, suffix.empty() ? kTitle : (std::string(kTitle) + " - " + suffix).c_str());
}

void toggle_fullscreen() {
    if (!g_window) return;
    const bool full = (SDL_GetWindowFlags(g_window) & SDL_WINDOW_FULLSCREEN_DESKTOP) != 0;
    SDL_SetWindowFullscreen(g_window, full ? 0 : SDL_WINDOW_FULLSCREEN_DESKTOP);
}

void resize_window(int w, int h) {
    if (g_window && w > 0 && h > 0) SDL_SetWindowSize(g_window, w, h);
}

}

}
