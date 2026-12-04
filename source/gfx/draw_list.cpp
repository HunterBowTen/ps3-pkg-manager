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
    clips_.push_back(clips_[clip_].intersect(real_px));
    clip_ = (uint32_t)clips_.size() - 1;
}

void DrawList::pop_clip() {
    if (clip_stack_.empty()) return;
    clip_ = clip_stack_.back();
    clip_stack_.pop_back();
}

bool DrawList::add(Quad q, const Rect& bounds) {
    q.program = program_of(q.op);
    q.clip = q.op == Op::Clear ? 0 : clip_;
    if (q.op != Op::Clear && bounds.intersect(clips_[q.clip]).empty()) return false;
    const bool textured = q.op == Op::Image || q.op == Op::ImageRounded;
    const Image* image = textured && !q.tex ? q.image : nullptr;
    const TextureId tex = textured ? q.tex : kNoTexture;
    const uint32_t index = (uint32_t)quads_.size();
    quads_.push_back(q);
    if (!batches_.empty()) {
        Batch& last = batches_.back();
        if (last.program == q.program && last.tex == tex && last.image == image && last.clip_index == q.clip &&
            last.first + last.count == index) {
            ++last.count;
            return true;
        }
    }
    batches_.push_back({q.program, tex, image, clips_[q.clip], q.clip, index, 1});
    return true;
}

void quad_vertices(const Quad& q, Vertex out[4]) {
    const bool picture = q.op == Op::Image || q.op == Op::ImageRounded;
    const Color top = picture ? ((uint32_t)std::min(255, std::max(0, q.i[0])) << 24) | 0xFFFFFF : q.color;
    const Color bottom = q.op == Op::Gradient ? q.color2 : top;
    const float x0 = (float)q.r.x, y0 = (float)q.r.y, x1 = (float)q.r.right(), y1 = (float)q.r.bottom();
    const float xs[4] = {x0, x1, x1, x0}, ys[4] = {y0, y0, y1, y1};
    const float us[4] = {0, 1, 1, 0}, vs[4] = {0, 0, 1, 1};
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

}
