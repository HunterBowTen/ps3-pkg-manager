#include "gfx/ui_atlas.h"

#include <algorithm>

namespace gfx {

namespace {

Rect join_rect(const Rect& a, const Rect& b) {
    if (a.empty()) return b;
    if (b.empty()) return a;
    const int x0 = std::min(a.x, b.x), y0 = std::min(a.y, b.y);
    return {x0, y0, std::max(a.right(), b.right()) - x0, std::max(a.bottom(), b.bottom()) - y0};
}

int round_up(int v, int step) { return (v + step - 1) / step * step; }

}

UiAtlas::UiAtlas() { reset(); }

void UiAtlas::reset() {
    shadow_.assign((size_t)kSize * kSize, 0);
    shelves_.clear();
    sprites_.clear();
    held_.clear();
    for (int y = 0; y < kWhite; ++y)
        for (int x = 0; x < kWhite; ++x) shadow_[(size_t)y * kSize + x] = 0xFFFFFFFFu;
    Shelf first;
    first.y = 0;
    first.h = kWhite;
    first.x = kWhite;
    shelves_.push_back(first);
    bottom_ = kWhite;
}

const UiAtlas::Sprite* UiAtlas::find(uint64_t key) const {
    auto it = sprites_.find(key);
    return it == sprites_.end() ? nullptr : &it->second;
}

bool UiAtlas::place(int w, int h, int* x, int* y, Shelf** shelf) {
    const int sh = round_up(h, kShelfStep);
    Shelf* best = nullptr;
    for (Shelf& s : shelves_)
        if (s.h == sh && s.x + w <= kSize) {
            best = &s;
            break;
        }
    if (!best && bottom_ + sh <= kSize && w <= kSize) {
        Shelf s;
        s.y = bottom_;
        s.h = sh;
        s.x = 0;
        shelves_.push_back(s);
        bottom_ += sh;
        best = &shelves_.back();
    }
    if (!best)
        for (Shelf& s : shelves_)
            if (s.h >= h && s.x + w <= kSize && (!best || s.h < best->h)) best = &s;
    if (!best) return false;
    *x = best->x;
    *y = best->y;
    best->x += w;
    *shelf = best;
    return true;
}

const UiAtlas::Sprite* UiAtlas::add_mask(uint64_t key, const uint8_t* mask, int w, int h, int stride) {
    if (const Sprite* s = find(key)) return s;
    if (w <= 0 || h <= 0 || !mask || w + 2 > kSize || h + 2 > kSize) return nullptr;
    int x = 0, y = 0;
    Shelf* shelf = nullptr;
    if (!place(w + 2, h + 2, &x, &y, &shelf)) return nullptr;
    for (int row = 0; row < h; ++row) {
        const uint8_t* m = mask + (size_t)row * stride;
        uint32_t* d = shadow_.data() + (size_t)(y + 1 + row) * kSize + x + 1;
        for (int i = 0; i < w; ++i) {
            const uint32_t a = m[i];
            d[i] = (a << 24) | (a << 16) | (a << 8) | a;
        }
    }
    shelf->dirty = join_rect(shelf->dirty, Rect{x, y, w + 2, h + 2});
    Sprite s;
    s.x = (uint16_t)(x + 1);
    s.y = (uint16_t)(y + 1);
    s.w = (uint16_t)w;
    s.h = (uint16_t)h;
    return &(sprites_[key] = s);
}

bool UiAtlas::dirty() const {
    if (!held_.empty()) return true;
    for (const Shelf& s : shelves_)
        if (!s.dirty.empty()) return true;
    return false;
}

std::vector<Rect> UiAtlas::take_dirty() {
    std::vector<Rect> out;
    out.swap(held_);
    for (Shelf& s : shelves_) {
        if (s.dirty.empty()) continue;
        const int x0 = s.dirty.x / kAlignPixels * kAlignPixels;
        const int x1 = std::min(kSize, round_up(s.dirty.right(), kAlignPixels));
        out.push_back({x0, s.dirty.y, x1 - x0, s.dirty.h});
        s.dirty = Rect{};
    }
    return out;
}

void UiAtlas::keep_dirty(const std::vector<Rect>& rects) { held_.insert(held_.end(), rects.begin(), rects.end()); }

}
