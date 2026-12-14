#include "gfx/canvas.h"

#include <math.h>

#include <algorithm>

#include "gfx/font.h"
#include "gfx/gpu.h"
#include "gfx/image.h"

namespace gfx {

namespace {
float g_scale = 1.f;

Rect join(const Rect& a, const Rect& b) {
    if (a.empty()) return b;
    if (b.empty()) return a;
    const int x0 = std::min(a.x, b.x), y0 = std::min(a.y, b.y);
    return {x0, y0, std::max(a.right(), b.right()) - x0, std::max(a.bottom(), b.bottom()) - y0};
}

bool invisible(Color c) { return (c >> 24) == 0; }
}

void set_render_scale(float scale) { g_scale = scale > 0.1f ? scale : 1.f; }
float render_scale() { return g_scale; }

Canvas::Canvas(uint32_t* pixels, int pw, int ph, int lw, int lh)
    : list_(&own_list_), target_(&own_target_), immediate_(true), pw_(pw), ph_(ph), lw_(lw), lh_(lh),
      s_(lh > 0 ? (float)ph / lh : 1.f) {
    own_list_.reset(pw, ph, lw, lh);
    own_target_.set_target(pixels, pw, ph);
}

Canvas::Canvas(DrawList& list, SoftwareBackend* target, int pw, int ph, int lw, int lh)
    : list_(&list), target_(target), immediate_(false), pw_(pw), ph_(ph), lw_(lw), lh_(lh),
      s_(lh > 0 ? (float)ph / lh : 1.f) {
    list.reset(pw, ph, lw, lh);
    glyph_cache_hold(true);
}

Canvas::Canvas(GpuLink& gpu, int pw, int ph, int lw, int lh)
    : list_(&gpu.begin_frame(pw, ph, lw, lh)), target_(nullptr), gpu_(&gpu), immediate_(false), pw_(pw), ph_(ph),
      lw_(lw), lh_(lh), s_(lh > 0 ? (float)ph / lh : 1.f) {
    glyph_cache_hold(true);
}

Canvas::~Canvas() {
    if (immediate_) return;
    flush();
    glyph_cache_hold(false);
}

uint32_t* Canvas::pixels() {
    flush();
    return target_ ? target_->pixels() : nullptr;
}

void Canvas::flush() {
    const size_t end = list_->quads().size();
    if (gpu_) {
        if (end > replayed_) gpu_->layers(replayed_, end);
        replayed_ = end;
        return;
    }
    if (target_ && end > replayed_) target_->render(*list_, replayed_, end);
    replayed_ = end;
}

void Canvas::add(const Quad& q, const Rect& bounds) {
    if (!list_->add(q, bounds)) return;
    if (immediate_) {
        flush();
        list_->drop_quads();
        replayed_ = 0;
    }
}

int Canvas::px(int v) const { return s_ == 1.f ? v : (int)lroundf(v * s_); }

Rect Canvas::px(const Rect& r) const {
    if (s_ == 1.f) return r;
    const int x0 = px(r.x), y0 = px(r.y), x1 = px(r.right()), y1 = px(r.bottom());
    return {x0, y0, x1 - x0, y1 - y0};
}

void Canvas::push_clip(const Rect& r) { list_->push_clip(px(r)); }

void Canvas::pop_clip() { list_->pop_clip(); }

void Canvas::clear(Color c) {
    Quad q;
    q.op = Op::Clear;
    q.r = {0, 0, pw_, ph_};
    q.color = c;
    add(q, q.r);
}

void Canvas::fill(const Rect& r, Color c) {
    if (invisible(c)) return;
    Quad q;
    q.op = Op::Fill;
    q.r = px(r);
    q.color = c;
    add(q, q.r);
}

void Canvas::fill_rounded(const Rect& logical, int radius, Color c) {
    if (invisible(c)) return;
    Quad q;
    q.r = px(logical);
    q.color = c;
    radius = std::min(px(radius), std::min(q.r.w, q.r.h) / 2);
    q.op = radius > 0 ? Op::RoundedFill : Op::Fill;
    q.i[0] = radius;
    add(q, q.r);
}

void Canvas::fill_rounded_except(const Rect& r, int radius, Color c, const Rect& hole) {
    const Rect h = hole.intersect(r);
    if (h.empty()) {
        fill_rounded(r, radius, c);
        return;
    }
    const Rect parts[4] = {{r.x, r.y, r.w, h.y - r.y},
                           {r.x, h.bottom(), r.w, r.bottom() - h.bottom()},
                           {r.x, h.y, h.x - r.x, h.h},
                           {h.right(), h.y, r.right() - h.right(), h.h}};
    for (const Rect& part : parts) {
        if (part.empty()) continue;
        push_clip(part);
        fill_rounded(r, radius, c);
        pop_clip();
    }
}

void Canvas::stroke_rounded(const Rect& logical, int radius, int t, Color c) {
    if (invisible(c)) return;
    Quad q;
    q.op = Op::RoundedStroke;
    const Rect r = q.r = px(logical);
    q.color = c;
    t = std::max(1, px(t));
    radius = std::min(px(radius), std::min(r.w, r.h) / 2);
    q.i[0] = radius;
    q.i[1] = t;
    if (gpu_ && gpu_->layers_only() && radius > 0 && t < radius && (int64_t)r.w * r.h > kSplitRingPixels && r.w > 2 * radius + 2 &&
        r.h > 2 * radius + 2) {
        flush();
        const int side = 2 * radius + 2;
        for (int k = 0; k < 4; ++k) {
            const bool right = k & 1, lower = k & 2;
            Quad corner = q;
            corner.r = {right ? r.right() - side : r.x, lower ? r.bottom() - side : r.y, side, side};
            list_->push_clip({right ? r.right() - radius : r.x, lower ? r.bottom() - radius : r.y, radius, radius});
            add(corner, corner.r);
            list_->pop_clip();
            flush();
        }
        const Rect sides[4] = {{r.x + radius, r.y, r.w - 2 * radius, t},
                               {r.x + radius, r.bottom() - t, r.w - 2 * radius, t},
                               {r.x, r.y + radius, t, r.h - 2 * radius},
                               {r.right() - t, r.y + radius, t, r.h - 2 * radius}};
        for (const Rect& sr : sides) {
            Quad f;
            f.op = Op::Fill;
            f.r = sr;
            f.color = c;
            f.i[4] = kSolidFill;
            add(f, f.r);
        }
        flush();
        return;
    }
    Rect bounds = join(join(Rect{r.x + radius, r.y, r.w - 2 * radius, t}, Rect{r.x + radius, r.bottom() - t, r.w - 2 * radius, t}),
                       join(Rect{r.x, r.y + radius, t, r.h - 2 * radius}, Rect{r.right() - t, r.y + radius, t, r.h - 2 * radius}));
    if (radius > 0) bounds = join(bounds, r);
    add(q, bounds);
}

void Canvas::fill_vgradient(const Rect& logical, Color top, Color bottom) {
    if (invisible(top) && invisible(bottom)) return;
    Quad q;
    q.op = Op::Gradient;
    q.r = px(logical);
    q.color = top;
    q.color2 = bottom;
    add(q, q.r);
}

void Canvas::fill_circle(int lcx, int lcy, int lradius, Color c) {
    if (invisible(c)) return;
    Quad q;
    q.op = Op::Circle;
    const int cx = px(lcx), cy = px(lcy), radius = px(lradius);
    q.i[0] = cx;
    q.i[1] = cy;
    q.i[2] = radius;
    q.r = {cx - radius, cy - radius, 2 * radius + 1, 2 * radius + 1};
    q.color = c;
    add(q, q.r);
}

void Canvas::stroke_circle(int lcx, int lcy, int lradius, int lt, Color c) {
    if (invisible(c)) return;
    Quad q;
    q.op = Op::Ring;
    const int cx = px(lcx), cy = px(lcy), radius = px(lradius);
    q.i[0] = cx;
    q.i[1] = cy;
    q.i[2] = radius;
    q.i[3] = std::max(1, px(lt));
    q.r = {cx - radius, cy - radius, 2 * radius + 1, 2 * radius + 1};
    q.color = c;
    add(q, q.r);
}

void Canvas::line(float x0, float y0, float x1, float y1, float thickness, Color c) {
    if (invisible(c)) return;
    Quad q;
    q.op = Op::Line;
    x0 *= s_;
    y0 *= s_;
    x1 *= s_;
    y1 *= s_;
    thickness = std::max(1.f, thickness * s_);
    q.f[0] = x0;
    q.f[1] = y0;
    q.f[2] = x1;
    q.f[3] = y1;
    q.f[4] = thickness;
    const int bx0 = (int)floorf(std::min(x0, x1) - thickness), bx1 = (int)ceilf(std::max(x0, x1) + thickness);
    const int by0 = (int)floorf(std::min(y0, y1) - thickness), by1 = (int)ceilf(std::max(y0, y1) + thickness);
    q.r = {bx0, by0, bx1 - bx0 + 1, by1 - by0 + 1};
    q.color = c;
    add(q, q.r);
}

void Canvas::draw_image(const Image& img, int x, int y, int opacity) {
    if (!img.drawable() || opacity <= 0) return;
    Quad q;
    q.op = Op::Image;
    q.image = &img;
    q.i[0] = opacity;
    const float k = s_ / img.density;
    if (fabsf(k - 1.f) < 0.01f) q.r = {px(x), px(y), img.w, img.h};
    else q.r = {px(x), px(y), std::max(1, (int)lroundf(img.w * k)), std::max(1, (int)lroundf(img.h * k))};
    if (gpu_) {
        flush();
        q.clip = list_->clip_index();
        if (!q.r.intersect(list_->clip()).empty()) gpu_->picture(q, img);
        return;
    }
    add(q, q.r);
    if (!immediate_) flush();
}

void Canvas::draw_image_in(const Image& img, const Rect& dst, int opacity) {
    if (!img.drawable() || opacity <= 0) return;
    Quad q;
    q.op = Op::Image;
    q.image = &img;
    q.i[0] = opacity;
    q.r = px(dst);
    if (q.r.w <= 0 || q.r.h <= 0) return;
    if (gpu_) {
        flush();
        q.clip = list_->clip_index();
        if (!q.r.intersect(list_->clip()).empty()) gpu_->picture(q, img);
        return;
    }
    add(q, q.r);
    if (!immediate_) flush();
}

void Canvas::draw_image_rounded(const Image& img, int x, int y, int radius) {
    if (!img.drawable()) return;
    const bool from_texture = gpu_ && gpu_->shape_program() && !gpu_->layers_only();
    if (radius > 0 && (gpu_ ? !from_texture : !pictures_from_textures())) img.pixels_wanted = true;
    if (img.px.empty() && !(from_texture && radius > 0)) {
        draw_image(img, x, y);
        return;
    }
    Quad q;
    q.image = &img;
    const float k = s_ / img.density;
    if (fabsf(k - 1.f) < 0.01f) q.r = {px(x), px(y), img.w, img.h};
    else q.r = {px(x), px(y), std::max(1, (int)lroundf(img.w * k)), std::max(1, (int)lroundf(img.h * k))};
    radius = std::min(px(radius), std::min(q.r.w, q.r.h) / 2);
    if (radius <= 0 && img.px.empty()) {
        draw_image(img, x, y);
        return;
    }
    q.op = radius > 0 ? Op::ImageRounded : Op::Image;
    q.i[0] = radius > 0 ? radius : 255;
    add(q, q.r);
    if (!immediate_) flush();
}

void Canvas::blend_mask(int x, int y, const uint8_t* mask, int mw, int mh, int stride, Color c, uint64_t key) {
    Quad q;
    q.op = Op::Glyph;
    q.r = {x, y, mw, mh};
    q.mask = mask;
    q.i[0] = stride;
    if (key) {
        q.i[1] = (int32_t)(uint32_t)key;
        q.i[2] = (int32_t)(uint32_t)(key >> 32);
        q.i[3] = 1;
    }
    q.color = c;
    add(q, q.r);
}

}
