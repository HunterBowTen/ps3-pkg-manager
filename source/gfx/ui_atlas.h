#pragma once
#include <stdint.h>

#include <unordered_map>
#include <vector>

#include "gfx/draw_list.h"

namespace gfx {

class UiAtlas {
public:
    static constexpr int kSize = kAtlasSize;
    static constexpr uint32_t kPitch = kAtlasSize * 4;
    static constexpr int kWhite = 4;
    static constexpr int kShelfStep = 4;
    static constexpr int kAlignPixels = 16;

    struct Sprite {
        uint16_t x = 0, y = 0, w = 0, h = 0;
        int16_t ox = 0, oy = 0;
    };

    UiAtlas();

    void reset();
    const Sprite* find(uint64_t key) const;
    const Sprite* add_mask(uint64_t key, const uint8_t* mask, int w, int h, int stride);

    bool dirty() const;
    std::vector<Rect> take_dirty();
    void keep_dirty(const std::vector<Rect>& rects);

    const uint32_t* pixels() const { return shadow_.data(); }
    uint32_t pixel(int x, int y) const { return shadow_[(size_t)y * kSize + x]; }
    size_t sprites() const { return sprites_.size(); }
    size_t shelves() const { return shelves_.size(); }
    int used_height() const { return bottom_; }

private:
    struct Shelf {
        int y = 0, h = 0, x = 0;
        Rect dirty;
    };
    bool place(int w, int h, int* x, int* y, Shelf** shelf);

    std::vector<uint32_t> shadow_;
    std::vector<Shelf> shelves_;
    std::unordered_map<uint64_t, Sprite> sprites_;
    std::vector<Rect> held_;
    int bottom_ = 0;
};

}
