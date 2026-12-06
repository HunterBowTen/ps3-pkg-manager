#include <stdlib.h>
#include <string.h>

#include <algorithm>
#include <atomic>
#include <thread>
#include <map>
#include <set>
#include <vector>

#include "gfx/canvas.h"
#include "gfx/draw_list.h"
#include "gfx/gpu.h"
#include "gfx/image.h"
#include "gfx/raster.h"
#include "gfx/font.h"
#include "test.h"

using gfx::ListExchange;
using gfx::StagingRing;
using gfx::TexturePool;

namespace {

struct FakeMemory : gfx::TextureMemory {
    uint32_t cap, used = 0, next = 0;
    std::map<uint32_t, uint32_t> live;
    std::vector<uint32_t> freed;
    explicit FakeMemory(uint32_t cap_bytes) : cap(cap_bytes) {}
    bool alloc(uint32_t bytes, uint32_t* offset) override {
        if (used + bytes > cap) return false;
        *offset = next;
        next += (bytes + 127) & ~127u;
        live[*offset] = bytes;
        used += bytes;
        return true;
    }
    void free(uint32_t offset) override {
        auto it = live.find(offset);
        if (it == live.end()) return;
        used -= it->second;
        live.erase(it);
        freed.push_back(offset);
    }
};

gfx::Image picture(int w, int h, uint32_t color = 0xFF336699u) {
    gfx::Image img;
    img.w = w;
    img.h = h;
    img.px.assign((size_t)w * h, color);
    img.opaque = (color >> 24) == 255;
    return img;
}

}

TEST(gpu_staging_ring_wraps_and_frees_in_order) {
    std::vector<uint8_t> mem(1024);
    StagingRing ring;
    ring.init(mem.data(), 1024);
    uint32_t a = 1, b = 1, c = 1, d = 1;
    CHECK(ring.alloc(300, &a) && a == 0);
    CHECK(ring.alloc(300, &b) && b == 384);
    CHECK(!ring.alloc(300, &c));
    CHECK(ring.alloc(200, &c) && c == 768);
    CHECK(!ring.alloc(1, &d));
    ring.free(b);
    CHECK(!ring.alloc(128, &d));
    ring.free(a);
    CHECK(ring.alloc(700, &d) && d == 0);
    CHECK(ring.used() > 0);
    ring.free(c);
    ring.free(d);
    CHECK(ring.used() == 0);
    CHECK(ring.alloc(1024, &a) && a == 0);
    CHECK(!ring.alloc(2048, &b));
}

TEST(gpu_texture_pool_deferred_free_and_lru) {
    std::vector<uint8_t> stage(1 << 20);
    StagingRing ring;
    ring.init(stage.data(), (uint32_t)stage.size());
    FakeMemory mem(1 << 20);
    TexturePool pool(&mem, &ring, 3 * 64 * 64);
    auto add = [&](void) {
        uint32_t off = 0;
        CHECK(ring.alloc(64 * 64, &off));
        return pool.add(16, 64, 64, off);
    };
    const gfx::TextureId a = add(), b = add(), c = add();
    CHECK(a && b && c && a != b && b != c);
    CHECK(pool.stats().pending == 3);
    std::vector<TexturePool::Upload> up;
    pool.uploads(1, 0, 1 << 20, up);
    CHECK(up.size() == 3 && pool.stats().resident == 3 && pool.stats().pending == 0);
    pool.collect(0);
    CHECK(ring.used() > 0);
    pool.collect(1);
    CHECK(ring.used() == 0);

    CHECK(pool.use(a, 5) != nullptr);
    pool.release(a);
    CHECK(!pool.usable(a));
    pool.collect(4);
    CHECK(mem.live.size() == 3);
    CHECK(pool.use(a, 5) != nullptr);
    pool.collect(5);
    CHECK(mem.live.size() == 2);
    CHECK(pool.use(a, 6) == nullptr);

    pool.touch(b, 7);
    pool.touch(c, 8);
    const gfx::TextureId d = add(), e = add();
    up.clear();
    pool.uploads(9, 6, 1 << 20, up);
    CHECK(up.size() == 1 && up[0].id == d);
    up.clear();
    pool.uploads(9, 6, 1 << 20, up);
    CHECK(up.empty() && pool.stats().pending == 1);
    up.clear();
    pool.uploads(10, 7, 1 << 20, up);
    CHECK(up.size() == 1 && up[0].id == e);
    CHECK(!pool.usable(b) && pool.usable(c) && pool.stats().evictions == 1);
    CHECK(pool.use(b, 10) == nullptr && pool.use(c, 10) != nullptr);

    pool.release(a);
    pool.release(b);
    CHECK(pool.stats().resident == 3);

    const gfx::TextureId f = add();
    pool.release(f);
    CHECK(pool.stats().pending == 0 && !pool.usable(f));
}

TEST(gpu_texture_pool_upload_budget_per_frame) {
    std::vector<uint8_t> stage(1 << 20);
    StagingRing ring;
    ring.init(stage.data(), (uint32_t)stage.size());
    FakeMemory mem(1 << 20);
    TexturePool pool(&mem, &ring, 1 << 20);
    for (int i = 0; i < 4; ++i) {
        uint32_t off = 0;
        CHECK(ring.alloc(64 * 100, &off));
        pool.add(16, 100, 64, off);
    }
    std::vector<TexturePool::Upload> up;
    pool.uploads(1, 0, 64 * 100 * 2, up);
    CHECK(up.size() == 2);
    up.clear();
    pool.uploads(2, 1, 10, up);
    CHECK(up.size() == 1);
    uint32_t off = 0;
    CHECK(ring.alloc(4096, &off));
    TexturePool small(&mem, &ring, 1024);
    const gfx::TextureId big = small.add(64, 64, 256, off);
    up.clear();
    small.uploads(1, 0, 1 << 20, up);
    CHECK(up.empty() && small.stats().refused == 1 && !small.usable(big));
}

TEST(gpu_list_exchange_triple_buffering) {
    ListExchange ex;
    int index = -1;
    bool fresh = true;
    CHECK(ex.take(&index, &fresh) == nullptr && !fresh && index == -1);
    gfx::DrawList* a = ex.acquire();
    ex.publish(a);
    CHECK(ex.pending() && ex.peek() >= 0);
    gfx::DrawList* shown = ex.take(&index, &fresh);
    CHECK(shown == a && fresh && !ex.pending());
    gfx::DrawList* b = ex.acquire();
    CHECK(b != a);
    ex.publish(b);
    gfx::DrawList* c = ex.acquire();
    CHECK(c != a && c != b);
    ex.publish(c);
    gfx::DrawList* d = ex.acquire();
    CHECK(d == b);
    shown = ex.take(&index, &fresh);
    CHECK(shown == c && fresh);
    shown = ex.take(&index, &fresh);
    CHECK(shown == c && !fresh);
    CHECK(ex.published() == 3);
    for (int i = 0; i < 100; ++i) {
        gfx::DrawList* l = ex.acquire();
        int cur = -1;
        bool f = false;
        if (i % 3 == 0) ex.take(&cur, &f);
        ex.publish(l);
        CHECK(ex.take(&cur, &f) == l);
    }
}

TEST(gpu_link_textures_follow_images) {
    std::vector<uint8_t> stage(4 << 20);
    StagingRing ring;
    ring.init(stage.data(), (uint32_t)stage.size());
    FakeMemory mem(64 << 20);
    TexturePool pool(&mem, &ring, 64 << 20);
    gfx::set_texture_pool(&pool);
    ListExchange exchange;
    gfx::GpuLink link(&ring, &pool, &exchange);
    link.begin_frame(64, 64, 64, 64);
    {
        gfx::Image edge = picture(3, 2, 0x80FF8040u);
        edge.px[1] = 0x00FFFFFFu;
        edge.px[2] = 0xFF102030u;
        const gfx::TextureId id = link.texture_for(edge);
        CHECK(id != 0);
        std::vector<TexturePool::Upload> up;
        pool.uploads(1, 0, 1 << 20, up);
        CHECK(up.size() == 1 && up[0].pitch == 64 && up[0].w == 3 && up[0].h == 2);
        const uint32_t* row = (const uint32_t*)ring.at(up[0].staging);
        CHECK(row[0] == 0x80804020u);
        CHECK(row[1] == 0x00000000u);
        CHECK(row[2] == 0xFF102030u);
        CHECK(link.texture_for(edge) == id);
        gfx::Image copy = edge;
        CHECK(copy.texture.id == 0);
        const gfx::TextureId copied = link.texture_for(copy);
        CHECK(copied && copied != id);
        gfx::Image moved = std::move(copy);
        CHECK(moved.texture.id == copied && link.texture_for(moved) == copied);
        edge.px.assign(edge.px.size() + 1, 0xFFFFFFFFu);
        const gfx::TextureId again = link.texture_for(edge);
        CHECK(again && again != id && !pool.usable(id));
    }
    CHECK(pool.stats().pending + pool.stats().resident <= 1);
    pool.collect(10);
    CHECK(pool.stats().resident == 0 && pool.stats().pending == 0);
    gfx::set_texture_pool(nullptr);
}

TEST(gpu_texture_buckets) {
    CHECK(gfx::texture_bucket(40) == 256);
    CHECK(gfx::texture_bucket(256) == 256);
    CHECK(gfx::texture_bucket(257) == 512);
    CHECK(gfx::texture_bucket(240) == 256 && gfx::texture_bucket(240 * 115 / 100) == 512);
    CHECK(gfx::texture_bucket(200 * 115 / 100) == 256);
    CHECK(gfx::texture_bucket(700) == 1024 && gfx::texture_bucket(1200) == 1024);
    for (int d = 1; d <= 1024; ++d) CHECK(gfx::texture_bucket(d) >= d);
    CHECK(gfx::texture_pitch(300) == 1216 && gfx::texture_pitch(16) == 64 && gfx::texture_pitch(512) == 2048);
}


namespace {

struct FakeRsx {
    StagingRing ring;
    std::vector<uint8_t> stage = std::vector<uint8_t>(32 << 20);
    FakeMemory mem{256u << 20};
    TexturePool pool{&mem, &ring, 256u << 20};
    ListExchange exchange;
    gfx::GpuLink link{&ring, &pool, &exchange};
    std::map<gfx::TextureId, std::vector<uint32_t>> textures;
    uint32_t frame = 0;
    FakeRsx() {
        ring.init(stage.data(), (uint32_t)stage.size());
        gfx::set_texture_pool(&pool);
    }
    ~FakeRsx() { gfx::set_texture_pool(nullptr); }

    void draw(std::vector<uint32_t>& px, int pw, int ph) {
        ++frame;
        pool.collect(frame - 1);
        int index;
        bool fresh;
        const gfx::DrawList* list = exchange.take(&index, &fresh);
        std::vector<TexturePool::Upload> ups;
        pool.uploads(frame, frame - 1, 1ull << 40, ups);
        for (const auto& u : ups) {
            std::vector<uint32_t>& t = textures[u.id];
            t.resize((size_t)u.w * u.h);
            for (uint32_t y = 0; y < u.h; ++y) memcpy(&t[(size_t)y * u.w], ring.at(u.staging + y * u.pitch), u.w * 4);
        }
        px.assign((size_t)pw * ph, 0xFF000000u);
        if (!list) return;
        for (const gfx::Quad& q : list->quads()) {
            if (q.op != gfx::Op::Image) {
                CHECK(q.op == gfx::Op::Fill || q.op == gfx::Op::Gradient || q.op == gfx::Op::Clear);
                gfx::Vertex v[4];
                gfx::quad_vertices(q, v);
                const gfx::Rect clip = list->clips()[q.clip].intersect(q.r);
                for (int y = clip.y; y < clip.bottom(); ++y) {
                    const float t = (y + 0.5f - q.r.y) / q.r.h;
                    uint32_t c[4];
                    for (int k = 0; k < 4; ++k) c[k] = (uint32_t)(v[0].rgba[k] + (v[3].rgba[k] - v[0].rgba[k]) * t + 0.5f);
                    for (int x = clip.x; x < clip.right(); ++x) {
                        uint32_t& d = px[(size_t)y * pw + x];
                        const uint32_t dr = (d >> 16) & 255, dg = (d >> 8) & 255, db = d & 255;
                        d = 0xFF000000u | (std::min(255u, c[0] + dr * (255 - c[3]) / 255) << 16) |
                            (std::min(255u, c[1] + dg * (255 - c[3]) / 255) << 8) | std::min(255u, c[2] + db * (255 - c[3]) / 255);
                    }
                }
                continue;
            }
            const TexturePool::Texture* tex = pool.use(q.tex, frame);
            CHECK(q.op == gfx::Op::Image && tex);
            if (!tex) continue;
            CHECK((int)tex->w == q.r.w && (int)tex->h == q.r.h);
            const std::vector<uint32_t>& t = textures[q.tex];
            const gfx::Rect clip = list->clips()[q.clip].intersect(q.r);
            for (int y = clip.y; y < clip.bottom(); ++y)
                for (int x = clip.x; x < clip.right(); ++x) {
                    uint32_t s = t[(size_t)(y - q.r.y) * tex->w + (x - q.r.x)];
                    const uint32_t op = (uint32_t)q.i[0];
                    uint32_t& d = px[(size_t)y * pw + x];
                    uint32_t out = 0xFF000000u;
                    const uint32_t sa = (s >> 24) * op / 255;
                    for (int sh = 0; sh < 24; sh += 8) {
                        const uint32_t sc = ((s >> sh) & 255) * op / 255, dc = (d >> sh) & 255;
                        out |= std::min(255u, sc + dc * (255 - sa) / 255) << sh;
                    }
                    d = out;
                }
        }
    }
};

gfx::Image transparent_icon() {
    gfx::Image img = picture(20, 20, 0xFF20C040u);
    for (int y = 0; y < 20; ++y)
        for (int x = 0; x < 20; ++x)
            if ((x - 10) * (x - 10) + (y - 10) * (y - 10) > 64) img.px[(size_t)y * 20 + x] = 0x40FFFFFFu;
    img.opaque = false;
    return img;
}

void scene(gfx::Canvas& c, int shift, const gfx::Image& cover, const gfx::Image& icon, gfx::Color accent) {
    c.fill_vgradient({0, 0, 640, 360}, gfx::rgb(0x101828), gfx::rgb(0x05070D));
    c.fill_rounded({420, 20, 200, 300}, 18, gfx::with_alpha(gfx::rgb(0x1B2540), 230));
    static uint8_t mask[12 * 16];
    for (size_t i = 0; i < sizeof mask; ++i) mask[i] = (uint8_t)((i * 37) & 255);
    c.push_clip({0, 40, 400, 300});
    for (int i = 0; i < 6; ++i) {
        const int x = 20 + (i % 3) * 120, y = 50 + (i / 3) * 140 + shift;
        c.fill_rounded({x - 4, y + 6, 100, 120}, 10, gfx::with_alpha(gfx::rgb(0), 60));
        c.fill_rounded({x, y, 100, 120}, 8, gfx::rgb(0x1E4FD2));
        c.fill_vgradient({x + 4, y + 4, 92, 14}, gfx::rgb(0x2A6FE6), gfx::rgb(0x0B3C9E));
        c.draw_image(cover, x + 4, y + 20);
        for (int k = 0; k < 5; ++k) c.blend_mask(x + k * 13, y + 124, mask, 12, 16, 12, gfx::rgb(0xFFFFFF), 77 + k);
        if (i == 4) c.stroke_rounded({x - 6, y - 6, 112, 132}, 12, 3, accent);
    }
    c.pop_clip();
    c.fill_circle(500, 200, 30, gfx::with_alpha(accent, 180));
    c.stroke_circle(560, 200, 20, 4, gfx::rgb(0xFFFFFF));
    c.line(440, 260, 600, 300, 3, gfx::rgb(0xE0E0E0));
    c.draw_image(icon, 450, 60);
    c.draw_image_rounded(cover, 500, 60, 12);
}

int worst_difference(const std::vector<uint32_t>& a, const std::vector<uint32_t>& b) {
    int worst = 0;
    for (size_t i = 0; i < a.size(); ++i)
        for (int sh = 0; sh < 24; sh += 8) worst = std::max(worst, abs((int)((a[i] >> sh) & 255) - (int)((b[i] >> sh) & 255)));
    return worst;
}

}

TEST(gpu_layers_composite_like_the_rasteriser) {
    const int pw = 640, ph = 360;
    const gfx::Image cover = picture(92, 96, 0xFFC08030u), icon = transparent_icon();
    std::vector<uint32_t> cpu((size_t)pw * ph, 0xFF000000u), gpu;
    {
        gfx::Canvas c(cpu.data(), pw, ph, pw, ph);
        scene(c, 0, cover, icon, gfx::rgb(0x40A0FF));
    }
    FakeRsx rsx;
    {
        gfx::Canvas c(rsx.link, pw, ph, pw, ph);
        scene(c, 0, cover, icon, gfx::rgb(0x40A0FF));
    }
    rsx.link.publish();
    rsx.draw(gpu, pw, ph);
    CHECK(worst_difference(cpu, gpu) <= 3);
    const gfx::GpuLink::Stats s = rsx.link.take_stats();
    CHECK(s.layers >= 8 && s.misses + s.hits == s.layers && s.hits >= 4 && s.pictures == 7 && s.solids == 7);
    CHECK(!rsx.link.redraw_owed());
}

TEST(gpu_layers_are_cached_by_content) {
    const int pw = 640, ph = 360;
    const gfx::Image cover = picture(92, 96, 0xFFC08030u), icon = transparent_icon();
    FakeRsx rsx;
    std::vector<uint32_t> out;
    auto frame = [&](int shift, gfx::Color accent) {
        {
            gfx::Canvas c(rsx.link, pw, ph, pw, ph);
            scene(c, shift, cover, icon, accent);
        }
        rsx.link.publish();
        rsx.draw(out, pw, ph);
        return rsx.link.take_stats();
    };
    const gfx::GpuLink::Stats first = frame(0, gfx::rgb(0x40A0FF));
    CHECK(first.misses > 0);
    const gfx::GpuLink::Stats same = frame(0, gfx::rgb(0x40A0FF));
    CHECK(same.misses == 0 && same.hits == first.layers && same.raster_px == 0 && same.copied_bytes == 0);
    const gfx::GpuLink::Stats moved = frame(-140, gfx::rgb(0x40A0FF));
    CHECK(moved.hits > moved.misses);
    std::vector<uint32_t> cpu((size_t)pw * ph, 0xFF000000u);
    {
        gfx::Canvas c(cpu.data(), pw, ph, pw, ph);
        scene(c, -140, cover, icon, gfx::rgb(0x40A0FF));
    }
    CHECK(worst_difference(cpu, out) <= 3);
    frame(-140, gfx::rgb(0x40A0FF));
    const gfx::GpuLink::Stats recoloured = frame(-140, gfx::rgb(0xFF4060));
    CHECK(recoloured.misses >= 1 && recoloured.misses <= 3 && recoloured.hits >= recoloured.layers - 3);
}

gfx::Image black_icon(int size, uint32_t centre) {
    gfx::Image img = picture(size, size, 0xFF000000u);
    for (int y = size / 4; y < size * 3 / 4; ++y)
        for (int x = size / 4; x < size * 3 / 4; ++x) img.px[(size_t)y * size + x] = centre;
    return img;
}

TEST(gpu_layers_never_reuse_another_image_at_the_same_address) {
    const int pw = 320, ph = 200, size = 114;
    FakeRsx rsx;
    std::vector<uint32_t> out;
    auto frame = [&](const gfx::Image& icon) {
        {
            gfx::Canvas c(rsx.link, pw, ph, pw, ph);
            c.fill({0, 0, pw, ph}, gfx::rgb(0x202020));
            c.draw_image_rounded(icon, 40, 40, 12);
        }
        rsx.link.publish();
        rsx.draw(out, pw, ph);
        return rsx.link.take_stats();
    };
    const uint32_t* buffer;
    {
        gfx::Image first = black_icon(size, 0xFF1ED760u);
        buffer = first.px.data();
        frame(first);
        CHECK(out[(size_t)(40 + size / 2) * pw + 40 + size / 2] == 0xFF1ED760u);
        gfx::Image second;
        second.w = second.h = size;
        second.px = std::move(first.px);
        CHECK(second.px.data() == buffer);
        for (int y = size / 4; y < size * 3 / 4; ++y)
            for (int x = size / 4; x < size * 3 / 4; ++x) second.px[(size_t)y * size + x] = 0xFFE50914u;
        const gfx::GpuLink::Stats s = frame(second);
        CHECK(s.misses >= 1);
        CHECK(out[(size_t)(40 + size / 2) * pw + 40 + size / 2] == 0xFFE50914u);
    }
}

TEST(gpu_big_rings_are_corners_and_sides) {
    const int pw = 640, ph = 360;
    auto scene_ring = [](gfx::Canvas& c, int w, int h) {
        c.fill({0, 0, 640, 360}, gfx::rgb(0x101828));
        c.stroke_rounded({40, 30, w, h}, 20, 3, gfx::with_alpha(gfx::rgb(0x40A0FF), 200));
        c.stroke_rounded({330, 30, w - 40, h - 20}, 26, 4, gfx::rgb(0xFFFFFF));
    };
    FakeRsx rsx;
    std::vector<uint32_t> out;
    auto frame = [&](int w, int h) {
        {
            gfx::Canvas c(rsx.link, pw, ph, pw, ph);
            scene_ring(c, w, h);
        }
        rsx.link.publish();
        rsx.draw(out, pw, ph);
        return rsx.link.take_stats();
    };
    for (const auto& size : {std::pair<int, int>{260, 300}, {250, 290}, {271, 305}}) {
        const gfx::GpuLink::Stats st = frame(size.first, size.second);
        std::vector<uint32_t> cpu((size_t)pw * ph, 0xFF000000u);
        {
            gfx::Canvas c(cpu.data(), pw, ph, pw, ph);
            scene_ring(c, size.first, size.second);
        }
        CHECK(worst_difference(cpu, out) <= 3);
        CHECK(st.layers == 8 && st.solids >= 1 + 8);
        CHECK(st.raster_px <= 8u * 26 * 26);
        if (size.first != 260) CHECK(st.misses == 0);
    }
}

TEST(gpu_layers_group_near_draws) {
    FakeRsx rsx;
    {
        gfx::Canvas c(rsx.link, 1920, 1080, 1920, 1080);
        c.fill({0, 0, 1920, 1080}, gfx::rgb(0x101010));
        c.fill({100, 100, 50, 20}, gfx::rgb(0xFF0000));
        c.fill({155, 100, 50, 20}, gfx::rgb(0xFF0000));
        c.fill({900, 700, 50, 20}, gfx::rgb(0xFF0000));
    }
    const auto& q = rsx.exchange.peek() >= 0 ? rsx.link.scratch().quads() : rsx.link.scratch().quads();
    CHECK(q.size() == 4);
    const gfx::GpuLink::Stats s = rsx.link.take_stats();
    CHECK(s.layers == 2 && s.solids == 1);
    rsx.link.publish();
}

TEST(gpu_ui_and_display_threads) {
    FakeRsx rsx;
    std::atomic<bool> done{false};
    std::atomic<uint32_t> drawn{0};
    std::thread display([&] {
        uint32_t frame = 0;
        while (!done) {
            ++frame;
            rsx.pool.collect(frame - 1);
            int index;
            bool fresh;
            const gfx::DrawList* list = rsx.exchange.take(&index, &fresh);
            std::vector<TexturePool::Upload> ups;
            rsx.pool.uploads(frame, frame - 1, 1 << 20, ups);
            if (list)
                for (const gfx::Batch& b : list->batches())
                    if (b.tex) rsx.pool.use(b.tex, frame);
            ++drawn;
        }
    });
    for (int i = 0; i < 300; ++i) {
        gfx::Image cover = picture(16 + i % 7, 16, 0xFF000000u | (uint32_t)i);
        {
            gfx::Canvas c(rsx.link, 320, 180, 320, 180);
            c.fill({0, 0, 320, 180}, gfx::rgb(0x101010));
            c.fill_rounded({10 + i % 50, 10, 60, 40}, 6, gfx::rgb(0x3060FF));
            c.draw_image(cover, 100, 100);
        }
        rsx.link.publish();
        while (rsx.exchange.pending() && drawn < 100000) std::this_thread::yield();
    }
    done = true;
    display.join();
    CHECK(drawn > 0);
}
