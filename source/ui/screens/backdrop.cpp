#include "ui/screens/backdrop.h"

namespace ui {
namespace detail {

namespace backdrop {

namespace {

constexpr int kSmallW = 32, kSmallH = 18;

int channel(gfx::Color c, int shift) { return (int)((c >> shift) & 255); }

int ramp(int y, int h) { return h > 1 ? y * 255 / (h - 1) : 0; }

int darkness(int t) { return 120 + (225 - 120) * t / 255; }

int art_weight(int dark) { return 80 * (255 - dark) / 255; }

float art_weight_at(float y, int h) {
    const float t = h > 1 ? std::max(0.f, std::min(255.f, y * 255.f / (h - 1))) : 0.f;
    const float dark = 120.f + (225 - 120) * t / 255.f;
    return 80.f * (255.f - dark) / 255.f;
}

}

gfx::Color base_row(gfx::Color top, gfx::Color bottom, int y, int h) {
    const int t = ramp(y, h);
    const int dark = darkness(t);
    gfx::Color out = 0xFF000000u;
    for (int k = 0; k < 3; ++k) {
        const int shift = 16 - 8 * k;
        const int g = (channel(top, shift) * (255 - t) + channel(bottom, shift) * t) / 255;
        const int v = (g * (255 - 80) / 255 * (255 - dark) + channel(bottom, shift) * dark * 255 / 255) / 255;
        out |= (gfx::Color)std::min(255, std::max(0, v)) << shift;
    }
    return out;
}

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
    for (int y = 0; y < h; ++y) {
        const int cover = art_weight(darkness(ramp(y, h)));
        const gfx::Color base = base_row(top, bottom, y, h);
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
                const int top_row = channel(a, shift) * (256 - wx[x]) + channel(b, shift) * wx[x];
                const int bottom_row = channel(c, shift) * (256 - wx[x]) + channel(d, shift) * wx[x];
                const int sample = (top_row * (256 - wy) + bottom_row * wy) >> 16;
                v |= (uint32_t)std::min(255, channel(base, shift) + sample * cover / 255) << shift;
            }
            dst[x] = v;
        }
    }
    return out;
}

gfx::Image tint(const gfx::Image& small, gfx::Color top, gfx::Color bottom, int h) {
    gfx::Image out;
    if (small.px.empty() || small.w <= 0 || small.h <= 0 || h <= 0) return out;
    out.w = small.w;
    out.h = small.h;
    out.opaque = true;
    out.px.resize(small.px.size());
    for (int j = 0; j < small.h; ++j) {
        const float y = std::max(0.f, std::min((float)h - 1, (j + 0.5f) * h / small.h - 0.5f));
        const float weight = art_weight_at(y, h);
        const int row = (int)y;
        const gfx::Color upper = base_row(top, bottom, row, h), lower = base_row(top, bottom, std::min(h - 1, row + 1), h);
        const float between = y - row;
        const uint32_t* src = small.px.data() + (size_t)j * small.w;
        uint32_t* dst = out.px.data() + (size_t)j * small.w;
        for (int x = 0; x < small.w; ++x) {
            uint32_t v = 0xFF000000u;
            for (int k = 0; k < 3; ++k) {
                const int shift = 16 - 8 * k;
                const float base = channel(upper, shift) * (1 - between) + channel(lower, shift) * between;
                v |= (uint32_t)std::min(255, (int)lroundf(base + channel(src[x], shift) * weight / 255.f)) << shift;
            }
            dst[x] = v;
        }
    }
    return out;
}

void draw_art(Canvas& c, const gfx::Image& tinted, int opacity) {
    c.draw_image_in(tinted, {0, 0, c.width(), c.height()}, opacity);
}

}

namespace {

gfx::Image full_size(const gfx::Image& half, int w, int h, float density) {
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
    return out;
}

const gfx::Image* small_cover(const std::string& art) {
    const gfx::Image* img = cover_image(art, backdrop::kSmallW, backdrop::kSmallH, gfx::Fit::Cover);
    const float density = gfx::render_scale();
    const int w = std::max(1, (int)lroundf(backdrop::kSmallW * density));
    const int h = std::max(1, (int)lroundf(backdrop::kSmallH * density));
    return img && img->w == w && img->h == h && !img->px.empty() ? img : nullptr;
}

void count_made(uint64_t& n, uint64_t& us, uint64_t& max, uint64_t took, const char* where, const gfx::Image& made) {
    if (!lib::log_debug()) return;
    n++;
    us += took;
    max = std::max(max, took);
    if (n < 10) return;
    LOGD("backdrop: 10 made on %s, avg/max %.2f/%.2f ms, %dx%d (%d KB each)", where, us / 1000.0 / 10, max / 1000.0,
         made.w, made.h, made.w * made.h * 4 / 1024);
    n = us = max = 0;
}

}

void Backdrop::draw_on_gpu(const Context& ctx, Canvas& c, const std::string& art, bool plain) {
    Shared& s = *shared_;
    const Theme& t = theme();
    const uint64_t now = ctx.clock().now_ms();
    if (plain) {
        s.picture = gfx::Image();
        s.previous = gfx::Image();
        s.source.clear();
        s.fading = false;
        s.shown = Shown::Plain;
        draw_background(c);
        return;
    }
    const int ph = c.pixel_height();
    const bool restyled = s.tint_h != ph || s.tint_top != t.bg_top || s.tint_bottom != t.bg;
    if (restyled) s.source.clear();
    if (art != s.source) {
        const gfx::Image* small = small_cover(art);
        gfx::Image made;
        if (small) {
            const uint64_t started = ctx.clock().now_us();
            made = backdrop::tint(*small, t.bg_top, t.bg, ph);
            count_made(s.made_n, s.made_us, s.made_max, ctx.clock().now_us() - started, "the UI thread", made);
        }
        if (!made.empty()) {
            s.fading = !restyled && s.shown != Shown::Nothing;
            s.from_plain = s.shown == Shown::Plain || s.picture.empty();
            s.previous = s.fading && !s.from_plain ? std::move(s.picture) : gfx::Image();
            s.picture = std::move(made);
            s.swapped_ms = now;
            s.source = art;
            s.tint_h = ph;
            s.tint_top = t.bg_top;
            s.tint_bottom = t.bg;
        }
    }
    if (s.picture.empty()) {
        s.shown = Shown::Plain;
        draw_background(c);
        return;
    }
    const uint64_t since = now - s.swapped_ms;
    if (s.fading && since >= kFadeMs) {
        s.fading = false;
        s.previous = gfx::Image();
    }
    const int part = s.fading ? (int)(since * 255 / kFadeMs) : 255;
    if (s.fading && s.from_plain) draw_background(c);
    else if (s.fading) backdrop::draw_art(c, s.previous, 255);
    backdrop::draw_art(c, s.picture, part);
    s.shown = Shown::Art;
    if (s.fading) {
        note_motion();
        lib::request_redraw();
    }
}

void Backdrop::draw(const Context& ctx, Canvas& c, const std::string& art, int blur) {
    const std::string& mode = ctx.store.catalog()->config().background;
    const bool plain = (blur == 0 ? mode == "plain" : blur < 0) || art.empty();
    if (c.gpu()) {
        draw_on_gpu(ctx, c, art, plain);
        return;
    }
    const int pw = c.pixel_width(), ph = c.pixel_height();
    const float density = c.scale();
    const std::string want = plain ? std::string("plain") : art;
    const int hw = (pw + 1) / 2, hh = (ph + 1) / 2;
    Shared& s = *shared_;
    const bool sized = s.picture.w == pw && s.picture.h == ph && s.picture.density == density;
    if (!sized) s.source.clear();
    if (want != s.source) {
        if (plain || !sized) {
            gfx::draw_stats::Scope timed(gfx::draw_stats::kBackdrop);
            gfx::Image full;
            full.w = pw;
            full.h = ph;
            full.opaque = true;
            full.density = density;
            full.px.assign((size_t)pw * ph, 0xFF000000u);
            {
                Canvas on(full.px.data(), pw, ph, c.width(), c.height());
                draw_background(on);
            }
            s.picture = std::move(full);
            s.source = "plain";
            ++s.generation;
        }
        if (!plain && !s.building) {
            const gfx::Image* small = small_cover(art);
            if (small) {
                s.building = true;
                const Theme& t = theme();
                const gfx::Image copy = *small;
                const gfx::Color top = t.bg_top, bottom = t.bg;
                const uint64_t generation = ++s.generation;
                std::shared_ptr<Shared> shared = shared_;
                lib::run_async(
                    [shared, copy, top, bottom, pw, ph, hw, hh, density, generation, want, &ctx = ctx]() {
                        const uint64_t started = ctx.clock().now_us();
                        auto made = std::make_shared<gfx::Image>(
                            full_size(backdrop::compose(copy, top, bottom, hw, hh), pw, ph, density));
                        const uint64_t took = ctx.clock().now_us() - started;
                        lib::post([shared, made, generation, want, took]() {
                            shared->building = false;
                            count_made(shared->made_n, shared->made_us, shared->made_max, took, "a worker", *made);
                            if (generation == shared->generation && made->w == shared->picture.w &&
                                made->h == shared->picture.h && made->density == shared->picture.density) {
                                shared->picture = std::move(*made);
                                shared->source = want;
                            }
                            lib::request_redraw();
                        });
                    },
                    0);
            }
        }
    }
    c.draw_image(s.picture, 0, 0);
}

}
}
