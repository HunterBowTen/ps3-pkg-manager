#include <string.h>

#include <map>
#include <vector>

#include "gfx/gpu.h"
#include "gfx/ui_atlas.h"
#include "test.h"

using gfx::UiAtlas;

namespace {

std::vector<uint8_t> coverage(int w, int h, uint8_t seed) {
    std::vector<uint8_t> m((size_t)w * h);
    for (size_t i = 0; i < m.size(); ++i) m[i] = (uint8_t)(seed + i * 29);
    return m;
}

bool white_block(const UiAtlas& a) {
    for (int y = 0; y < UiAtlas::kWhite; ++y)
        for (int x = 0; x < UiAtlas::kWhite; ++x)
            if (a.pixel(x, y) != 0xFFFFFFFFu) return false;
    return true;
}

struct Memory : gfx::TextureMemory {
    uint32_t next = 0x10000;
    bool alloc(uint32_t bytes, uint32_t* offset) override {
        *offset = next;
        next += (bytes + 127) & ~127u;
        return true;
    }
    void free(uint32_t) override {}
};

}

TEST(ui_atlas_places_and_pads_sprites) {
    UiAtlas a;
    CHECK(white_block(a) && a.pixel(UiAtlas::kWhite, 0) == 0 && a.pixel(0, UiAtlas::kWhite) == 0);
    const std::vector<uint8_t> m = coverage(7, 9, 11);
    const UiAtlas::Sprite* s = a.add_mask(1, m.data(), 7, 9, 7);
    CHECK(s && s->w == 7 && s->h == 9);
    if (!s) return;
    for (int y = 0; y < 9; ++y)
        for (int x = 0; x < 7; ++x) {
            const uint32_t c = m[(size_t)y * 7 + x];
            CHECK(a.pixel(s->x + x, s->y + y) == ((c << 24) | (c << 16) | (c << 8) | c));
        }
    for (int x = -1; x <= 7; ++x) {
        CHECK(a.pixel(s->x + x, s->y - 1) == 0);
        CHECK(a.pixel(s->x + x, s->y + 9) == 0);
    }
    for (int y = -1; y <= 9; ++y) {
        CHECK(a.pixel(s->x - 1, s->y + y) == 0);
        CHECK(a.pixel(s->x + 7, s->y + y) == 0);
    }
    CHECK(a.add_mask(1, m.data(), 7, 9, 7) == s && a.sprites() == 1);
    const UiAtlas::Sprite* t = a.add_mask(2, m.data(), 7, 9, 7);
    CHECK(t && t->y == s->y && t->x >= s->x + 7 + 2);
    const std::vector<uint8_t> tall = coverage(5, 20, 3);
    const UiAtlas::Sprite* u = a.add_mask(3, tall.data(), 5, 20, 5);
    CHECK(u && u->y >= s->y + 9 + 1 && a.shelves() == 3);
    CHECK(a.add_mask(4, m.data(), 2000, 9, 7) == nullptr);
}

TEST(ui_atlas_fills_up_and_resets_with_its_white_texel) {
    UiAtlas a;
    const std::vector<uint8_t> m = coverage(126, 126, 5);
    int placed = 0;
    for (uint64_t key = 10; key < 200; ++key)
        if (a.add_mask(key, m.data(), 126, 126, 126)) ++placed;
        else break;
    CHECK(placed == 56);
    CHECK(a.add_mask(999, m.data(), 126, 126, 126) == nullptr);
    const std::vector<uint8_t> small = coverage(2, 2, 9);
    CHECK(a.add_mask(1000, small.data(), 2, 2, 2) != nullptr);
    a.reset();
    CHECK(a.sprites() == 0 && white_block(a) && a.find(10) == nullptr && !a.dirty());
    CHECK(a.pixel(500, 500) == 0);
    CHECK(a.add_mask(10, m.data(), 126, 126, 126) != nullptr);
}

TEST(ui_atlas_dirty_rects_are_aligned_and_one_per_shelf) {
    UiAtlas a;
    const std::vector<uint8_t> m = coverage(10, 12, 1);
    for (uint64_t k = 0; k < 5; ++k) CHECK(a.add_mask(k, m.data(), 10, 12, 10));
    const std::vector<uint8_t> tall = coverage(10, 30, 1);
    CHECK(a.add_mask(50, tall.data(), 10, 30, 10));
    std::vector<gfx::Rect> d = a.take_dirty();
    CHECK(d.size() == 2);
    for (const gfx::Rect& r : d) CHECK(r.x % 16 == 0 && r.w % 16 == 0 && r.w > 0 && r.right() <= UiAtlas::kSize);
    CHECK(d[0].x == 0 && d[0].y == 4 && d[0].w == 64 && d[0].h == 14);
    CHECK(!a.dirty() && a.take_dirty().empty());
    const UiAtlas::Sprite* s = a.add_mask(6, m.data(), 10, 12, 10);
    d = a.take_dirty();
    CHECK(s && d.size() == 1 && d[0].x <= s->x - 1 && d[0].right() >= s->x + s->w + 1 && d[0].x % 16 == 0);
    a.keep_dirty(d);
    CHECK(a.dirty() && a.take_dirty().size() == 1);
}

TEST(ui_atlas_updates_are_queued_outside_the_upload_budget) {
    std::vector<uint8_t> stage(8 << 20);
    gfx::StagingRing ring;
    ring.init(stage.data(), (uint32_t)stage.size());
    Memory mem;
    gfx::TexturePool pool(&mem, &ring, 64 << 20);
    uint32_t base = 0;
    CHECK(ring.alloc(UiAtlas::kPitch * UiAtlas::kSize, &base));
    const gfx::TextureId big = pool.add(UiAtlas::kSize, UiAtlas::kSize, UiAtlas::kPitch, base);
    uint32_t other_off = 0;
    CHECK(ring.alloc(64 * 4, &other_off));
    const gfx::TextureId first = pool.add(16, 4, 64, other_off, true);
    uint32_t a = 0, b = 0;
    CHECK(ring.alloc(64 * 16, &a) && ring.alloc(32 * 4, &b));
    const uint64_t sa = pool.update(big, {32, 8, 64, 16}, a, 64 * 4);
    const uint64_t sb = pool.update(big, {16, 100, 32, 4}, b, 32 * 4);
    CHECK(sa == 1 && sb == 2 && pool.queued_serial() == 2);
    CHECK(pool.update(big, {1020, 0, 16, 4}, b, 64) == 0);
    std::vector<gfx::TexturePool::Patch> patches;
    pool.updates(1, patches);
    CHECK(patches.empty() && pool.applied_serial() == 0);
    std::vector<gfx::TexturePool::Upload> ups;
    pool.uploads(1, 0, 1, ups);
    CHECK(ups.size() == 1 && ups[0].id == first);
    pool.updates(1, patches);
    CHECK(patches.empty());
    ups.clear();
    pool.uploads(2, 1, 1, ups);
    CHECK(ups.size() == 1 && ups[0].id == big);
    pool.updates(2, patches);
    CHECK(patches.size() == 2 && pool.applied_serial() == 2);
    const gfx::TexturePool::Texture* t = pool.use(big, 2);
    CHECK(t != nullptr);
    if (t && patches.size() == 2) {
        CHECK(patches[0].offset == t->offset + 8 * UiAtlas::kPitch + 32 * 4 && patches[0].pitch == UiAtlas::kPitch);
        CHECK(patches[0].staging == a && patches[0].staging_pitch == 256 && patches[0].w == 64 && patches[0].h == 16);
        CHECK(patches[1].offset == t->offset + 100 * UiAtlas::kPitch + 16 * 4 && patches[1].offset % 64 == 0);
    }
    CHECK(pool.stats().patches == 2);
    pool.release(big);
    uint32_t c = 0;
    CHECK(ring.alloc(64, &c));
    CHECK(pool.update(big, {0, 0, 16, 1}, c, 64) == 0);
}
