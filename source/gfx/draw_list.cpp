#include "gfx/draw_list.h"

#include <algorithm>

namespace gfx {

Color mix(Color a, Color b, int t) {
    const int u = 255 - t;
    auto ch = [&](int shift) { return ((((a >> shift) & 255) * u + ((b >> shift) & 255) * t) / 255) << shift; };
    return (Color)(ch(24) | ch(16) | ch(8) | ch(0));
}

Rect Rect::intersect(const Rect& o) const {
    const int x1 = std::max(x, o.x), y1 = std::max(y, o.y);
    const int x2 = std::min(right(), o.right()), y2 = std::min(bottom(), o.bottom());
    return {x1, y1, std::max(0, x2 - x1), std::max(0, y2 - y1)};
}

namespace {

bool same_rect(const Rect& a, const Rect& b) { return a.x == b.x && a.y == b.y && a.w == b.w && a.h == b.h; }

}

Program program_of(Op op) {
    switch (op) {
    case Op::Clear:
    case Op::Fill:
    case Op::Gradient: return Program::Solid;
    case Op::Image: return Program::Textured;
    case Op::Glyph: return Program::Text;
    default: return Program::Shape;
    }
}

void DrawList::reset(int pw, int ph, int lw, int lh) {
    pw_ = pw;
    ph_ = ph;
    lw_ = lw;
    lh_ = lh;
    quads_.clear();
    batches_.clear();
    direct_ = 0;
    reordered_ = 0;
    atlas_serial_ = 0;
    clips_.clear();
    clips_.push_back({0, 0, pw, ph});
    clip_stack_.clear();
    clip_ = 0;
}

void DrawList::drop_quads() {
    quads_.clear();
    batches_.clear();
}

void DrawList::push_clip(const Rect& real_px) {
    clip_stack_.push_back(clip_);
    const Rect r = clips_[clip_].intersect(real_px);
    if (!same_rect(clips_.back(), r)) clips_.push_back(r);
    clip_ = (uint32_t)clips_.size() - 1;
}

void DrawList::pop_clip() {
    if (clip_stack_.empty()) return;
    clip_ = clip_stack_.back();
    clip_stack_.pop_back();
}

bool DrawList::add(Quad q, const Rect& bounds) {
    const bool textured = q.op == Op::Image || q.op == Op::ImageRounded || (q.tex && q.op != Op::Clear);
    q.program = textured && q.tex ? (q.op == Op::ImageRounded ? Program::TexturedRounded : Program::Textured)
                                  : program_of(q.op);
    q.clip = q.op == Op::Clear ? 0 : clip_;
    if (q.op != Op::Clear && bounds.intersect(clips_[q.clip]).empty()) return false;
    const Image* image = textured && !q.tex ? q.image : nullptr;
    const TextureId tex = textured ? q.tex : kNoTexture;
    if (reorder_ && merge_back(q, image, tex)) return true;
    const uint32_t index = (uint32_t)quads_.size();
    quads_.push_back(q);
    if (!batches_.empty()) {
        Batch& last = batches_.back();
        if (last.program == q.program && last.tex == tex && last.image == image && same_rect(last.clip, clips_[q.clip]) &&
            last.first + last.count == index) {
            ++last.count;
            return true;
        }
    }
    batches_.push_back({q.program, tex, image, clips_[q.clip], q.clip, index, 1});
    return true;
}

bool DrawList::merge_back(const Quad& q, const Image* image, TextureId tex) {
    if (batches_.size() < 2) return false;
    Batch& last = batches_.back();
    Batch& before = batches_[batches_.size() - 2];
    if (last.program == q.program && last.tex == tex && last.image == image && same_rect(last.clip, clips_[q.clip]))
        return false;
    if (before.program != q.program || before.tex != tex || before.image != image ||
        !same_rect(before.clip, clips_[q.clip]))
        return false;
    for (uint32_t i = last.first; i < last.first + last.count; ++i)
        if (!quads_[i].r.intersect(q.r).empty()) return false;
    quads_.insert(quads_.begin() + last.first, q);
    ++before.count;
    ++last.first;
    ++reordered_;
    return true;
}

void quad_vertices(const Quad& q, Vertex out[4]) {
    const bool picture = q.op == Op::Image || q.op == Op::ImageRounded;
    const int opacity = q.op == Op::ImageRounded ? 255 : q.i[0];
    const Color top = picture ? ((uint32_t)std::min(255, std::max(0, opacity)) << 24) | 0xFFFFFF : q.color;
    const Color bottom = q.op == Op::Gradient ? q.color2 : top;
    const float x0 = (float)q.r.x, y0 = (float)q.r.y, x1 = (float)q.r.right(), y1 = (float)q.r.bottom();
    const float xs[4] = {x0, x1, x1, x0}, ys[4] = {y0, y0, y1, y1};
    float u0 = 0, v0 = 0, u1 = 1, v1 = 1;
    if (q.u1 || q.v1) {
        u0 = q.u0 / (float)kAtlasSize;
        v0 = q.v0 / (float)kAtlasSize;
        u1 = q.u1 / (float)kAtlasSize;
        v1 = q.v1 / (float)kAtlasSize;
    }
    const float us[4] = {u0, u1, u1, u0}, vs[4] = {v0, v0, v1, v1};
    for (int k = 0; k < 4; ++k) {
        Vertex& v = out[k];
        v.x = xs[k];
        v.y = ys[k];
        v.u = us[k];
        v.v = vs[k];
        const Color c = k >= 2 ? bottom : top;
        const uint32_t a = q.op == Op::Clear ? 255u : c >> 24;
        v.rgba[0] = (uint8_t)((((c >> 16) & 255) * a + 127) / 255);
        v.rgba[1] = (uint8_t)((((c >> 8) & 255) * a + 127) / 255);
        v.rgba[2] = (uint8_t)(((c & 255) * a + 127) / 255);
        v.rgba[3] = (uint8_t)a;
    }
}

bool shape_program(Program p) { return p == Program::Shape || p == Program::TexturedRounded; }

void quad_shape_vertices(const Quad& q, ShapeVertex out[4]) {
    Vertex base[4];
    quad_vertices(q, base);
    const bool local = q.program == Program::Shape;
    const Rect& box = q.shape_box.empty() ? q.r : q.shape_box;
    const float cx = box.x + box.w * 0.5f, cy = box.y + box.h * 0.5f;
    for (int k = 0; k < 4; ++k) {
        out[k].base = base[k];
        if (local) {
            out[k].base.u = base[k].x - cx;
            out[k].base.v = base[k].y - cy;
        }
        for (int i = 0; i < 4; ++i) out[k].shape[i] = q.shape[i];
    }
}

}
