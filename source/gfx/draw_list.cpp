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
    clip_ = store_clip(clips_[clip_].intersect(real_px));
}

uint32_t DrawList::store_clip(const Rect& r) {
    if (same_rect(clips_.front(), r)) return 0;
    if (!same_rect(clips_.back(), r)) clips_.push_back(r);
    return (uint32_t)clips_.size() - 1;
}

void DrawList::pop_clip() {
    if (clip_stack_.empty()) return;
    clip_ = clip_stack_.back();
    clip_stack_.pop_back();
}

bool DrawList::add(Quad q, const Rect& bounds) {
    q.clip = q.op == Op::Clear ? 0 : clip_;
    if (q.op != Op::Clear && bounds.intersect(clips_[q.clip]).empty()) return false;
    batch(q);
    return true;
}

bool DrawList::add_clipped(Quad q, const Rect& clip) {
    q.clip = q.op == Op::Clear ? 0 : store_clip(clips_.front().intersect(clip));
    if (q.op != Op::Clear && q.r.intersect(clips_[q.clip]).empty()) return false;
    batch(q);
    return true;
}

void DrawList::add_visible(Quad& q) {
    q.clip = 0;
    if (!batches_.empty() && batches_.back().clip_index && batches_.back().clip.contains(q.r))
        q.clip = batches_.back().clip_index;
    batch(q);
}

void DrawList::record(const Quad& q, const Rect& bounds) {
    if (q.op != Op::Clear && bounds.intersect(clip()).empty()) return;
    quads_.push_back(q);
    quads_.back().clip = q.op == Op::Clear ? 0 : clip_;
}

void DrawList::batch(Quad& q) {
    const bool textured = q.op == Op::Image || q.op == Op::ImageRounded || (q.tex && q.op != Op::Clear);
    q.program = textured && q.tex ? (q.op == Op::ImageRounded ? Program::TexturedRounded : Program::Textured)
                                  : program_of(q.op);
    const Image* image = textured && !q.tex ? q.image : nullptr;
    const TextureId tex = textured ? q.tex : kNoTexture;
    const auto matches = [&](const Batch& b) {
        return b.program == q.program && b.tex == tex && b.image == image &&
               (b.clip_index == q.clip || same_rect(b.clip, clips_[q.clip]));
    };
    if (!batches_.empty() && matches(batches_.back())) {
        ++batches_.back().count;
    } else if (reorder_ && batches_.size() >= 2 && matches(batches_[batches_.size() - 2]) && merge_back(q)) {
        return;
    } else {
        batches_.push_back({q.program, tex, image, clips_[q.clip], q.clip, (uint32_t)quads_.size(), 1});
    }
    quads_.push_back(q);
}

bool DrawList::merge_back(const Quad& q) {
    Batch& last = batches_.back();
    Batch& before = batches_[batches_.size() - 2];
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
    const bool atlas = q.u1 || q.v1;
    const float u0 = atlas ? q.u0 / (float)kAtlasSize : 0, v0 = atlas ? q.v0 / (float)kAtlasSize : 0;
    const float u1 = atlas ? q.u1 / (float)kAtlasSize : 1, v1 = atlas ? q.v1 / (float)kAtlasSize : 1;
    const auto row = [&](int left, int right, float y, float v, Color c) {
        const uint32_t a = q.op == Op::Clear ? 255u : c >> 24;
        const auto channel = [a](uint32_t value) { return (uint8_t)(((value & 255) * a + 127) / 255); };
        Vertex vertex{x0, y, u0, v, {channel(c >> 16), channel(c >> 8), channel(c), (uint8_t)a}};
        out[left] = vertex;
        vertex.x = x1;
        vertex.u = u1;
        out[right] = vertex;
    };
    row(0, 1, y0, v0, top);
    row(3, 2, y1, v1, bottom);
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
