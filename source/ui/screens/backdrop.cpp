#include "ui/screens/backdrop.h"

namespace ui {
namespace detail {

namespace {

namespace backdrop {

gfx::Image compose(const gfx::Image& small, gfx::Color top, gfx::Color bottom, int w, int h) {
    gfx::Image out;
    out.w = w;
    out.h = h;
    out.opaque = true;
    out.px.resize((size_t)w * h);
    if (small.px.empty() || w <= 0 || h <= 0) return out;
    const int sw = small.w, sh = small.h;
    std::vector<int> x0(w), x1(w), wx(w);
    for (int x = 0; x < w; ++x) {
        const float sx = std::max(0.f, (x + 0.5f) * sw / w - 0.5f);
        x0[x] = std::min((int)sx, sw - 1);
        x1[x] = std::min(x0[x] + 1, sw - 1);
        wx[x] = (int)((sx - x0[x]) * 256);
    }
    auto ch = [](gfx::Color c, int shift) { return (int)((c >> shift) & 255); };
    for (int y = 0; y < h; ++y) {
        const int t = h > 1 ? y * 255 / (h - 1) : 0;
        const int dark = 120 + (225 - 120) * t / 255;
        const int cover = 80 * (255 - dark) / 255;
        int base[3];
        for (int k = 0; k < 3; ++k) {
            const int shift = 16 - 8 * k;
            const int g = (ch(top, shift) * (255 - t) + ch(bottom, shift) * t) / 255;
            base[k] = (g * (255 - 80) / 255 * (255 - dark) + ch(bottom, shift) * dark * 255 / 255) / 255;
        }
        const float sy = std::max(0.f, (y + 0.5f) * sh / h - 0.5f);
        const int y0 = std::min((int)sy, sh - 1), y1 = std::min(y0 + 1, sh - 1);
        const int wy = (int)((sy - y0) * 256);
        const uint32_t* r0 = small.px.data() + (size_t)y0 * sw;
        const uint32_t* r1 = small.px.data() + (size_t)y1 * sw;
        uint32_t* dst = out.px.data() + (size_t)y * w;
        for (int x = 0; x < w; ++x) {
            const uint32_t a = r0[x0[x]], b = r0[x1[x]], c = r1[x0[x]], d = r1[x1[x]];
            uint32_t v = 0xFF000000u;
            for (int k = 0; k < 3; ++k) {
                const int shift = 16 - 8 * k;
                const int top_row = ch(a, shift) * (256 - wx[x]) + ch(b, shift) * wx[x];
                const int bottom_row = ch(c, shift) * (256 - wx[x]) + ch(d, shift) * wx[x];
                const int sample = (top_row * (256 - wy) + bottom_row * wy) >> 16;
                v |= (uint32_t)std::min(255, base[k] + sample * cover / 255) << shift;
            }
            dst[x] = v;
        }
    }
    return out;
}

gfx::Image full_size(const gfx::Image& half, int w, int h, float density, const gfx::Rect* panel, int radius,
                     gfx::Color color) {
    gfx::Image out;
    out.opaque = true;
    out.density = density;
    if (half.px.empty() || w <= 0 || h <= 0) return out;
    out.w = w;
    out.h = h;
    out.px.resize((size_t)w * h);
    const int last_x = half.w - 1, last_y = half.h - 1;
    for (int y = 0; y < h; ++y) {
        uint32_t* dst = out.px.data() + (size_t)y * w;
        if ((y & 1) && std::min(y >> 1, last_y) == std::min((y - 1) >> 1, last_y)) {
            memcpy(dst, dst - w, (size_t)w * 4);
            continue;
        }
        const uint32_t* src = half.px.data() + (size_t)std::min(y >> 1, last_y) * half.w;
        for (int x = 0; x < w; ++x) dst[x] = src[std::min(x >> 1, last_x)];
    }
    if (panel && !panel->empty()) {
        Canvas on(out.px.data(), w, h, w, h);
        on.fill_rounded(*panel, radius, color);
    }
    return out;
}

gfx::Image finished(gfx::Image&& half, bool gpu, int w, int h, float density, const gfx::Rect* panel, int radius,
                    gfx::Color color) {
    if (!gpu) return full_size(half, w, h, density, panel, radius, color);
    half.opaque = true;
    half.density = density / 2;
    return std::move(half);
}

}

}

bool Backdrop::draw(const Context& ctx, Canvas& c, const std::string& art, const BackdropPanel* panel, int blur) {
    const std::string& mode = ctx.store.catalog()->config().background;
    const bool plain = (blur == 0 ? mode == "plain" : blur < 0) || arcade() || art.empty();
    const int pw = c.pixel_width(), ph = c.pixel_height();
    const float density = c.scale();
    const bool gpu = c.gpu() != nullptr;
    gfx::Rect at;
    int radius = 0;
    std::string panel_key;
    if (panel && !gpu) {
        at = c.px(panel->r).intersect({0, 0, pw, ph});
        radius = c.px(panel->radius);
        char key[96];
        snprintf(key, sizeof key, "|%d,%d,%d,%d,%d,%08x", at.x, at.y, at.w, at.h, radius, (unsigned)panel->color);
        panel_key = key;
    }
    const gfx::Color panel_color = panel ? panel->color : 0;
    const bool with_panel = panel && !gpu && !at.empty();
    const std::string want = (plain ? std::string(arcade() ? "arcade" : "plain") : art) + panel_key;
    const int hw = (pw + 1) / 2, hh = (ph + 1) / 2;
    Shared& s = *shared_;
    const bool sized = gpu ? s.picture.w == hw && s.picture.h == hh && s.picture.density == density / 2
                           : s.picture.w == pw && s.picture.h == ph && s.picture.density == density;
    if (!sized) s.source.clear();
    if (want != s.source) {
        if (plain || !sized || s.panel_key != panel_key) {
            gfx::draw_stats::Scope timed(gfx::draw_stats::kBackdrop);
            gfx::Image half;
            half.w = hw;
            half.h = hh;
            half.px.assign((size_t)hw * hh, 0xFF000000u);
            Canvas on(half.px.data(), hw, hh, c.width(), c.height());
            draw_background(on);
            if (panel) draw_chrome_fades(on, ctx.metrics, theme().bg);
            s.picture = backdrop::finished(std::move(half), gpu, pw, ph, density, with_panel ? &at : nullptr,
                                           radius, panel_color);
            s.with_panel = with_panel;
            s.panel_key = panel_key;
            s.source = plain ? want : std::string("plain") + panel_key;
            ++s.generation;
        }
        if (!plain && !s.building) {
            const gfx::Image* small = cover_image(art, 32, 18, gfx::Fit::Cover);
            if (small) {
                s.building = true;
                const Theme& t = theme();
                const gfx::Image copy = *small;
                const gfx::Color top = t.bg_top, bottom = t.bg;
                const uint64_t generation = ++s.generation;
                const bool fades = panel != nullptr;
                const int logical_w = c.width(), logical_h = c.height();
                const Metrics metrics = ctx.metrics;
                std::shared_ptr<Shared> shared = shared_;
                lib::run_async(
                    [shared, copy, top, bottom, pw, ph, hw, hh, density, generation, want, fades, with_panel,
                     at, radius, panel_color, panel_key, logical_w, logical_h, metrics, gpu, &ctx = ctx]() {
                        const uint64_t started = ctx.clock().now_us();
                        auto made = std::make_shared<gfx::Image>();
                        {
                            gfx::Image half = backdrop::compose(copy, top, bottom, hw, hh);
                            if (fades) {
                                Canvas on(half.px.data(), hw, hh, logical_w, logical_h);
                                draw_chrome_fades(on, metrics, bottom);
                            }
                            *made = backdrop::finished(std::move(half), gpu, pw, ph, density,
                                                       with_panel ? &at : nullptr, radius, panel_color);
                        }
                        const uint64_t took = ctx.clock().now_us() - started;
                        lib::post([shared, made, generation, want, took, with_panel, panel_key, gpu, &ctx = ctx]() {
                            shared->building = false;
                            if (lib::log_debug()) {
                                shared->made_n++;
                                shared->made_us += took;
                                shared->made_max = std::max(shared->made_max, took);
                                if (shared->made_n == 20) {
                                    LOGD("backdrop: 20 made on a worker, avg/max %.0f/%.0f ms",
                                         shared->made_us / 1000.0 / 20, shared->made_max / 1000.0);
                                    shared->made_n = shared->made_us = shared->made_max = 0;
                                }
                            }
                            if (generation == shared->generation && made->w == shared->picture.w &&
                                made->h == shared->picture.h && made->density == shared->picture.density &&
                                panel_key == shared->panel_key) {
                                if (gpu) {
                                    shared->previous = std::move(shared->picture);
                                    shared->swapped_ms = ctx.clock().now_ms();
                                }
                                shared->picture = std::move(*made);
                                shared->with_panel = with_panel;
                                shared->source = want;
                            }
                            lib::request_redraw();
                        });
                    },
                    0);
            }
        }
    }
    const uint64_t since = ctx.clock().now_ms() - s.swapped_ms;
    if (c.gpu() && !s.previous.empty() && since < kFadeMs && s.previous.w == s.picture.w &&
        s.previous.h == s.picture.h) {
        c.draw_image(s.previous, 0, 0);
        c.draw_image(s.picture, 0, 0, (int)(since * 255 / kFadeMs));
        lib::request_redraw();
    } else {
        if (!s.previous.empty()) s.previous = gfx::Image();
        c.draw_image(s.picture, 0, 0);
    }
    const bool baked = with_panel && s.with_panel && s.panel_key == panel_key;
    if (baked) set_fades_in_background(true);
    return baked;
}

}
}
