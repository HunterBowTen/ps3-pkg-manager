#include "gfx/raster.h"

#include <math.h>

#include <algorithm>
#include <optional>

#include "core/log.h"
#include "gfx/draw_stats.h"
#include "gfx/image.h"

namespace gfx {

namespace {

int corner_coverage(float dx, float dy, float radius) {
    const float d = sqrtf(dx * dx + dy * dy) - radius;
    if (d <= -0.5f) return 255;
    if (d >= 0.5f) return 0;
    return (int)((0.5f - d) * 255);
}

Image resampled(const Image& img, int dw, int dh) {
    Image out;
    out.w = dw;
    out.h = dh;
    out.opaque = img.opaque;
    out.px.resize((size_t)dw * dh);
    const float fx = (float)img.w / dw, fy = (float)img.h / dh;
    for (int y = 0; y < dh; ++y) {
        const float sy = std::max(0.f, (y + 0.5f) * fy - 0.5f);
        const int y0 = std::min((int)sy, img.h - 1), y1 = std::min(y0 + 1, img.h - 1);
        const int wy = (int)((sy - y0) * 256);
        for (int x = 0; x < dw; ++x) {
            const float sx = std::max(0.f, (x + 0.5f) * fx - 0.5f);
            const int x0 = std::min((int)sx, img.w - 1), x1 = std::min(x0 + 1, img.w - 1);
            const int wx = (int)((sx - x0) * 256);
            const uint32_t a = img.px[(size_t)y0 * img.w + x0], b = img.px[(size_t)y0 * img.w + x1];
            const uint32_t c = img.px[(size_t)y1 * img.w + x0], d = img.px[(size_t)y1 * img.w + x1];
            uint32_t v = 0;
            for (int sh = 0; sh < 32; sh += 8) {
                const int top = (int)((a >> sh) & 255) * (256 - wx) + (int)((b >> sh) & 255) * wx;
                const int bot = (int)((c >> sh) & 255) * (256 - wx) + (int)((d >> sh) & 255) * wx;
                v |= (uint32_t)(((top * (256 - wy) + bot * wy) >> 16) & 255) << sh;
            }
            out.px[(size_t)y * dw + x] = v;
        }
    }
    return out;
}

struct Raster {
    uint32_t* px_;
    int pw_, ph_;
    Rect clip_;

    void blend_pixel(int x, int y, Color c, int coverage) {
        if (x < clip_.x || y < clip_.y || x >= clip_.right() || y >= clip_.bottom()) return;
        const int a = (int)((c >> 24) * (uint32_t)coverage) / 255;
        if (a <= 0) return;
        uint32_t& d = px_[y * pw_ + x];
        if (a >= 255) { d = c | 0xFF000000u; return; }
        const uint32_t keep = 255 - a;
        const uint32_t rb = (((c & 0xFF00FF) * a + (d & 0xFF00FF) * keep) >> 8) & 0xFF00FF;
        const uint32_t g = (((c & 0x00FF00) * a + (d & 0x00FF00) * keep) >> 8) & 0x00FF00;
        d = 0xFF000000u | rb | g;
    }

    void clear(Color c) { std::fill(px_, px_ + (size_t)pw_ * ph_, c | 0xFF000000u); }

    void fill_raw(const Rect& r, Color c) {
        const Rect a = r.intersect(clip_);
        if (a.empty()) return;
        const int alpha = c >> 24;
        if (alpha == 0) return;
        if (draw_stats::g_on) {
            const uint64_t n = (uint64_t)a.w * a.h;
            (alpha == 255 ? draw_stats::g_solid_px : draw_stats::g_blended_px) += n;
            if (draw_stats::g_trace && alpha < 255 && n >= draw_stats::g_trace_min)
                LOG("fill trace: %dx%d at %d,%d alpha %d", a.w, a.h, a.x, a.y, alpha);
        }
        if (alpha == 255) {
            for (int y = a.y; y < a.bottom(); ++y) std::fill(px_ + y * pw_ + a.x, px_ + y * pw_ + a.right(), c);
            return;
        }
        const uint32_t keep = 255 - alpha, rb = (c & 0xFF00FF) * alpha, g = (c & 0x00FF00) * alpha;
        for (int y = a.y; y < a.bottom(); ++y) {
            uint32_t* row = px_ + y * pw_;
            for (int x = a.x; x < a.right(); ++x) {
                const uint32_t d = row[x];
                row[x] = 0xFF000000u | ((((d & 0xFF00FF) * keep + rb) >> 8) & 0xFF00FF) |
                         ((((d & 0x00FF00) * keep + g) >> 8) & 0x00FF00);
            }
        }
    }

    void fill_rounded_raw(const Rect& r, int radius, Color c) {
        radius = std::min(radius, std::min(r.w, r.h) / 2);
        if (radius <= 0) { fill_raw(r, c); return; }
        fill_raw({r.x, r.y + radius, r.w, r.h - 2 * radius}, c);
        for (int i = 0; i < radius; ++i) {
            const float dy = radius - i - 0.5f;
            int inset = radius;
            for (int j = 0; j < radius; ++j) {
                if (corner_coverage(radius - j - 0.5f, dy, (float)radius) == 255) { inset = j; break; }
            }
            fill_raw({r.x + inset, r.y + i, r.w - 2 * inset, 1}, c);
            fill_raw({r.x + inset, r.bottom() - 1 - i, r.w - 2 * inset, 1}, c);
            for (int j = 0; j < inset; ++j) {
                const int cov = corner_coverage(radius - j - 0.5f, dy, (float)radius);
                if (!cov) continue;
                blend_pixel(r.x + j, r.y + i, c, cov);
                blend_pixel(r.right() - 1 - j, r.y + i, c, cov);
                blend_pixel(r.x + j, r.bottom() - 1 - i, c, cov);
                blend_pixel(r.right() - 1 - j, r.bottom() - 1 - i, c, cov);
            }
        }
    }

    void stroke_rounded(const Rect& r, int radius, int t, Color c) {
        radius = std::min(radius, std::min(r.w, r.h) / 2);
        const float ro = (float)radius, ri = (float)std::max(0, radius - t);
        fill_raw({r.x + radius, r.y, r.w - 2 * radius, t}, c);
        fill_raw({r.x + radius, r.bottom() - t, r.w - 2 * radius, t}, c);
        fill_raw({r.x, r.y + radius, t, r.h - 2 * radius}, c);
        fill_raw({r.right() - t, r.y + radius, t, r.h - 2 * radius}, c);
        for (int i = 0; i < radius; ++i) {
            for (int j = 0; j < radius; ++j) {
                const float dx = radius - j - 0.5f, dy = radius - i - 0.5f;
                const int outer = corner_coverage(dx, dy, ro);
                const int inner = radius > t ? corner_coverage(dx, dy, ri) : 0;
                const int cov = std::max(0, outer - inner);
                if (!cov) continue;
                blend_pixel(r.x + j, r.y + i, c, cov);
                blend_pixel(r.right() - 1 - j, r.y + i, c, cov);
                blend_pixel(r.x + j, r.bottom() - 1 - i, c, cov);
                blend_pixel(r.right() - 1 - j, r.bottom() - 1 - i, c, cov);
            }
        }
    }

    void vgradient(const Rect& r, Color top, Color bottom) {
        for (int i = 0; i < r.h; ++i)
            fill_raw({r.x, r.y + i, r.w, 1}, mix(top, bottom, r.h > 1 ? i * 255 / (r.h - 1) : 0));
    }

    void fill_circle(int cx, int cy, int radius, Color c) {
        for (int y = -radius; y <= radius; ++y)
            for (int x = -radius; x <= radius; ++x) {
                const int cov = corner_coverage((float)x, (float)y, radius - 0.5f);
                if (cov) blend_pixel(cx + x, cy + y, c, cov);
            }
    }

    void stroke_circle(int cx, int cy, int radius, int t, Color c) {
        for (int y = -radius; y <= radius; ++y)
            for (int x = -radius; x <= radius; ++x) {
                const int cov = std::max(0, corner_coverage((float)x, (float)y, radius - 0.5f) -
                                                corner_coverage((float)x, (float)y, radius - 0.5f - t));
                if (cov) blend_pixel(cx + x, cy + y, c, cov);
            }
    }

    void line(float x0, float y0, float x1, float y1, float thickness, Color c) {
        const int bx0 = (int)floorf(std::min(x0, x1) - thickness), bx1 = (int)ceilf(std::max(x0, x1) + thickness);
        const int by0 = (int)floorf(std::min(y0, y1) - thickness), by1 = (int)ceilf(std::max(y0, y1) + thickness);
        const float vx = x1 - x0, vy = y1 - y0, len2 = std::max(1e-6f, vx * vx + vy * vy), half = thickness / 2;
        for (int y = by0; y <= by1; ++y)
            for (int x = bx0; x <= bx1; ++x) {
                const float px = x + 0.5f - x0, py = y + 0.5f - y0;
                const float t = std::max(0.f, std::min(1.f, (px * vx + py * vy) / len2));
                const float dx = px - t * vx, dy = py - t * vy;
                const float d = sqrtf(dx * dx + dy * dy) - half;
                if (d < 0.5f) blend_pixel(x, y, c, d <= -0.5f ? 255 : (int)((0.5f - d) * 255));
            }
    }

    void blit_raw(const Image& img, int x, int y, int opacity) {
        const Rect a = Rect{x, y, img.w, img.h}.intersect(clip_);
        if (a.empty() || img.px.empty()) return;
        for (int row = a.y; row < a.bottom(); ++row) {
            const uint32_t* src = img.px.data() + (size_t)(row - y) * img.w + (a.x - x);
            uint32_t* dst = px_ + row * pw_ + a.x;
            if (img.opaque && opacity >= 255) {
                std::copy(src, src + a.w, dst);
                continue;
            }
            for (int i = 0; i < a.w; ++i) {
                const uint32_t s = src[i];
                const int alpha = (int)(s >> 24) * opacity / 255;
                if (alpha <= 0) continue;
                if (alpha >= 255) { dst[i] = s; continue; }
                const uint32_t d = dst[i], keep = 255 - alpha;
                dst[i] = 0xFF000000u | ((((s & 0xFF00FF) * alpha + (d & 0xFF00FF) * keep) >> 8) & 0xFF00FF) |
                         ((((s & 0x00FF00) * alpha + (d & 0x00FF00) * keep) >> 8) & 0x00FF00);
            }
        }
    }

    void blit_rounded_raw(const Image& img, int x, int y, int radius) {
        radius = std::min(radius, std::min(img.w, img.h) / 2);
        const Rect saved = clip_;
        clip_ = clip_.intersect({x, y + radius, img.w, img.h - 2 * radius});
        blit_raw(img, x, y, 255);
        clip_ = saved;
        for (int i = 0; i < radius; ++i) {
            for (int band = 0; band < 2; ++band) {
                const int row = band == 0 ? i : img.h - 1 - i;
                const float dy = radius - i - 0.5f;
                for (int j = 0; j < img.w; ++j) {
                    int cov = 255;
                    if (j < radius) cov = corner_coverage(radius - j - 0.5f, dy, (float)radius);
                    else if (j >= img.w - radius) cov = corner_coverage(j - (img.w - radius) + 0.5f, dy, (float)radius);
                    if (!cov) continue;
                    const uint32_t s = img.px[(size_t)row * img.w + j];
                    blend_pixel(x + j, y + row, s | 0xFF000000u, cov * (int)(s >> 24) / 255);
                }
            }
        }
    }

    void blend_mask(int x, int y, const uint8_t* mask, int mw, int mh, int stride, Color c) {
        const Rect a = Rect{x, y, mw, mh}.intersect(clip_);
        if (a.empty()) return;
        const int ca = c >> 24;
        for (int row = a.y; row < a.bottom(); ++row) {
            const uint8_t* m = mask + (row - y) * stride + (a.x - x);
            uint32_t* d = px_ + row * pw_ + a.x;
            for (int i = 0; i < a.w; ++i) {
                const int cov = m[i];
                if (!cov) continue;
                const int alpha = ca == 255 ? cov : cov * ca / 255;
                if (alpha >= 255) { d[i] = c | 0xFF000000u; continue; }
                const uint32_t keep = 255 - alpha, dst = d[i];
                d[i] = 0xFF000000u | ((((c & 0xFF00FF) * alpha + (dst & 0xFF00FF) * keep) >> 8) & 0xFF00FF) |
                       ((((c & 0x00FF00) * alpha + (dst & 0x00FF00) * keep) >> 8) & 0x00FF00);
            }
        }
    }

    void image(const Image& img, const Rect& r, int opacity, int radius, bool rounded) {
        if (img.px.empty()) return;
        if (r.w == img.w && r.h == img.h) {
            if (rounded) blit_rounded_raw(img, r.x, r.y, radius);
            else blit_raw(img, r.x, r.y, opacity);
            return;
        }
        const Image scaled = resampled(img, r.w, r.h);
        if (rounded) blit_rounded_raw(scaled, r.x, r.y, radius);
        else blit_raw(scaled, r.x, r.y, opacity);
    }
};

draw_stats::Kind kind_of(Op op) {
    switch (op) {
    case Op::Circle:
    case Op::Ring:
    case Op::Line: return draw_stats::kShapes;
    case Op::Image:
    case Op::ImageRounded: return draw_stats::kImages;
    case Op::Glyph: return draw_stats::kText;
    default: return draw_stats::kFills;
    }
}

}

void SoftwareBackend::set_target(uint32_t* pixels, int pw, int ph) {
    px_ = pixels;
    pw_ = pw;
    ph_ = ph;
}

TextureId SoftwareBackend::upload(const Image& image) {
    auto copy = std::make_unique<Image>(image);
    if (!free_.empty()) {
        const TextureId id = free_.back();
        free_.pop_back();
        textures_[id - 1] = std::move(copy);
        return id;
    }
    textures_.push_back(std::move(copy));
    return (TextureId)textures_.size();
}

void SoftwareBackend::release(TextureId id) {
    if (id == kNoTexture || id > textures_.size() || !textures_[id - 1]) return;
    textures_[id - 1].reset();
    free_.push_back(id);
}

const Image* SoftwareBackend::texture(TextureId id) const {
    return id == kNoTexture || id > textures_.size() ? nullptr : textures_[id - 1].get();
}

void SoftwareBackend::render(const DrawList& list) { render(list, 0, list.quads().size()); }

void SoftwareBackend::render_region(const DrawList& list, size_t first, size_t end, const Rect& region,
                                    uint32_t* pixels) {
    if (region.empty()) return;
    uint32_t* const saved_px = px_;
    const int saved_w = pw_, saved_h = ph_;
    px_ = pixels - ((ptrdiff_t)region.y * region.w + region.x);
    pw_ = region.w;
    ph_ = region.bottom();
    region_ = region;
    render(list, first, end);
    region_ = Rect{};
    px_ = saved_px;
    pw_ = saved_w;
    ph_ = saved_h;
}

void SoftwareBackend::render(const DrawList& list, size_t first, size_t end) {
    if (!px_) return;
    const std::vector<Quad>& quads = list.quads();
    const std::vector<Rect>& clips = list.clips();
    end = std::min(end, quads.size());
    const Rect frame = region_.empty() ? Rect{0, 0, pw_, ph_} : region_;
    Raster r{px_, pw_, ph_, frame};
    std::optional<draw_stats::Scope> timed;
    int timed_kind = -1;
    for (size_t n = first; n < end; ++n) {
        const Quad& q = quads[n];
        if (draw_stats::g_on && kind_of(q.op) != timed_kind) {
            timed.reset();
            timed_kind = kind_of(q.op);
            timed.emplace((draw_stats::Kind)timed_kind);
        }
        r.clip_ = q.clip < clips.size() ? clips[q.clip].intersect(frame) : Rect{};
        switch (q.op) {
        case Op::Clear:
            if (region_.empty()) r.clear(q.color);
            else {
                r.clip_ = frame;
                r.fill_raw(frame, q.color | 0xFF000000u);
            }
            break;
        case Op::Fill: r.fill_raw(q.r, q.color); break;
        case Op::Gradient: r.vgradient(q.r, q.color, q.color2); break;
        case Op::RoundedFill: r.fill_rounded_raw(q.r, q.i[0], q.color); break;
        case Op::RoundedStroke: r.stroke_rounded(q.r, q.i[0], q.i[1], q.color); break;
        case Op::Circle: r.fill_circle(q.i[0], q.i[1], q.i[2], q.color); break;
        case Op::Ring: r.stroke_circle(q.i[0], q.i[1], q.i[2], q.i[3], q.color); break;
        case Op::Line: r.line(q.f[0], q.f[1], q.f[2], q.f[3], q.f[4], q.color); break;
        case Op::Image:
        case Op::ImageRounded: {
            const Image* img = q.tex ? texture(q.tex) : q.image;
            if (img) r.image(*img, q.r, q.i[0], q.i[0], q.op == Op::ImageRounded);
            break;
        }
        case Op::Glyph: r.blend_mask(q.r.x, q.r.y, q.mask, q.r.w, q.r.h, q.i[0], q.color); break;
        }
    }
}

}
