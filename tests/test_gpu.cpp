#include <math.h>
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
#include "ui/screens/backdrop.h"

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

float shape_distance(float lx, float ly, const float shape[4]) {
    const float qx = fabsf(lx) - shape[0] + shape[2], qy = fabsf(ly) - shape[1] + shape[2];
    const float ox = std::max(qx, 0.f), oy = std::max(qy, 0.f);
    return sqrtf(ox * ox + oy * oy) + std::min(std::max(qx, qy), 0.f) - shape[2];
}

float saturate(float v) { return std::min(1.f, std::max(0.f, v)); }

float shape_coverage(float lx, float ly, const float shape[4]) {
    const float d = shape_distance(lx, ly, shape);
    return saturate(0.5f - d) - saturate(0.5f - d - shape[3]);
}

float rounded_picture_coverage(float u, float v, const float shape[4]) {
    return saturate(0.5f - shape_distance((u * 2 - 1) * shape[0], (v * 2 - 1) * shape[1], shape));
}

uint32_t linear_sample(const std::vector<uint32_t>& t, int w, int h, float u, float v) {
    const float sx = std::max(0.f, std::min((float)w - 1, u - 0.5f)), sy = std::max(0.f, std::min((float)h - 1, v - 0.5f));
    const int x0 = (int)sx, y0 = (int)sy, x1 = std::min(x0 + 1, w - 1), y1 = std::min(y0 + 1, h - 1);
    const float wx = sx - x0, wy = sy - y0;
    uint32_t out = 0;
    for (int sh = 0; sh < 32; sh += 8) {
        auto at = [&](int x, int y) { return (float)((t[(size_t)y * w + x] >> sh) & 255); };
        const float top = at(x0, y0) * (1 - wx) + at(x1, y0) * wx, bottom = at(x0, y1) * (1 - wx) + at(x1, y1) * wx;
        out |= (uint32_t)lroundf(top * (1 - wy) + bottom * wy) << sh;
    }
    return out;
}

struct FakeRsx {
    StagingRing ring;
    std::vector<uint8_t> stage = std::vector<uint8_t>(32 << 20);
    FakeMemory mem{256u << 20};
    TexturePool pool{&mem, &ring, 256u << 20};
    ListExchange exchange;
    gfx::GpuLink link{&ring, &pool, &exchange};
    std::map<gfx::TextureId, std::vector<uint32_t>> textures;
    uint32_t frame = 0, patched = 0, glyphs = 0, atlas_quads = 0, shape_quads = 0, rounded_pictures = 0;
    bool linear_pictures = false;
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
        std::vector<TexturePool::Patch> patches;
        pool.updates(frame, patches);
        for (const auto& p : patches) {
            const TexturePool::Texture* tex = pool.use(p.id, frame);
            CHECK(tex != nullptr && p.x % 16 == 0 && p.w % 16 == 0 && p.offset == tex->offset + p.y * tex->pitch + p.x * 4);
            if (!tex) continue;
            std::vector<uint32_t>& t = textures[p.id];
            for (uint32_t y = 0; y < p.h; ++y)
                memcpy(&t[(size_t)(p.y + y) * tex->w + p.x], ring.at(p.staging + y * p.staging_pitch), p.w * 4);
            ++patched;
        }
        if (list) CHECK(pool.applied_serial() >= list->atlas_serial());
        px.assign((size_t)pw * ph, 0xFF000000u);
        if (!list) return;
        for (const gfx::Quad& q : list->quads()) {
            gfx::Vertex v[4];
            gfx::quad_vertices(q, v);
            const gfx::Rect clip = list->clips()[q.clip].intersect(q.r);
            const TexturePool::Texture* tex = q.tex ? pool.use(q.tex, frame) : nullptr;
            if (q.tex) {
                CHECK(tex != nullptr);
                if (!tex) continue;
                if (q.u1 || q.v1) ++atlas_quads;
                if (q.op == gfx::Op::Glyph) ++glyphs;
            } else if (q.program == gfx::Program::Shape) {
                CHECK(link.shape_program());
                ++shape_quads;
            } else {
                CHECK(q.op == gfx::Op::Fill || q.op == gfx::Op::Gradient || q.op == gfx::Op::Clear);
            }
            const bool rounded = q.program == gfx::Program::TexturedRounded;
            if (rounded) {
                CHECK(link.shape_program() && q.op == gfx::Op::ImageRounded && q.tex);
                ++rounded_pictures;
            }
            gfx::ShapeVertex sv[4];
            gfx::quad_shape_vertices(q, sv);
            const std::vector<uint32_t>* t = q.tex ? &textures[q.tex] : nullptr;
            for (int y = clip.y; y < clip.bottom(); ++y) {
                const float fy = (y + 0.5f - q.r.y) / q.r.h;
                uint32_t c[4];
                for (int k = 0; k < 4; ++k) c[k] = (uint32_t)(v[0].rgba[k] + (v[3].rgba[k] - v[0].rgba[k]) * fy + 0.5f);
                const int ty = tex ? std::min((int)tex->h - 1, (int)((v[0].v + (v[3].v - v[0].v) * fy) * tex->h)) : 0;
                for (int x = clip.x; x < clip.right(); ++x) {
                    uint32_t s = 0xFFFFFFFFu;
                    if (tex && linear_pictures && !q.u1 && !q.v1) {
                        const float fx = (x + 0.5f - q.r.x) / q.r.w;
                        s = linear_sample(*t, (int)tex->w, (int)tex->h, (v[0].u + (v[1].u - v[0].u) * fx) * tex->w,
                                          (v[0].v + (v[3].v - v[0].v) * fy) * tex->h);
                    } else if (tex) {
                        const float fx = (x + 0.5f - q.r.x) / q.r.w;
                        const int tx = std::min((int)tex->w - 1, (int)((v[0].u + (v[1].u - v[0].u) * fx) * tex->w));
                        s = (*t)[(size_t)ty * tex->w + tx];
                    }
                    uint32_t& d = px[(size_t)y * pw + x];
                    float cover = 1.f;
                    if (q.program == gfx::Program::Shape) {
                        const float fx = (x + 0.5f - q.r.x) / q.r.w, fy2 = (y + 0.5f - q.r.y) / q.r.h;
                        cover = shape_coverage(sv[0].base.u + (sv[1].base.u - sv[0].base.u) * fx,
                                               sv[0].base.v + (sv[3].base.v - sv[0].base.v) * fy2, sv[0].shape);
                    } else if (rounded) {
                        cover = rounded_picture_coverage((x + 0.5f - q.r.x) / q.r.w, (y + 0.5f - q.r.y) / q.r.h,
                                                         sv[0].shape);
                    }
                    auto times = [&](uint32_t a, uint32_t b) {
                        if (cover >= 1.f) return (a * b + 127) / 255;
                        return (uint32_t)lroundf(a * b / 255.f * cover);
                    };
                    const uint32_t sa = times(s >> 24, c[3]);
                    uint32_t out = 0xFF000000u;
                    for (int k = 0; k < 3; ++k) {
                        const int sh = 16 - 8 * k;
                        const uint32_t sc = times((s >> sh) & 255, c[k]), dc = (d >> sh) & 255;
                        out |= std::min(255u, sc + (dc * (255 - sa) + 127) / 255) << sh;
                    }
                    d = out;
                }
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
    CHECK(s.layers == 2 && s.misses == 2 && s.pictures == 7 && s.solids == 7 && s.shapes == 16 && s.raster_px < 20000);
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
    CHECK(worst_difference(cpu, out) <= 4);
    frame(-140, gfx::rgb(0x40A0FF));
    const gfx::GpuLink::Stats recoloured = frame(-140, gfx::rgb(0xFF4060));
    CHECK(recoloured.misses == 0 && recoloured.hits == recoloured.layers && recoloured.shape_sprites == 0);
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
        CHECK(st.layers == 0 && st.raster_px == 0 && st.shapes == 2 && st.solids == 1);
        CHECK(st.direct == 1 + 2 * 8);
        if (size.first != 260) CHECK(st.shape_sprites == 0 && st.atlas_uploads == 0);
    }
}

TEST(gpu_layers_group_near_draws) {
    FakeRsx rsx;
    {
        gfx::Canvas c(rsx.link, 1920, 1080, 1920, 1080);
        static uint8_t mask[50 * 20];
        for (size_t i = 0; i < sizeof mask; ++i) mask[i] = (uint8_t)(i * 7);
        c.fill({0, 0, 1920, 1080}, gfx::rgb(0x101010));
        c.blend_mask(100, 100, mask, 50, 20, 50, gfx::rgb(0xFF0000));
        c.blend_mask(155, 100, mask, 50, 20, 50, gfx::rgb(0xFF0000));
        c.blend_mask(900, 700, mask, 50, 20, 50, gfx::rgb(0xFF0000));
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

namespace {

bool fonts_ready() {
    static const bool ok = gfx::fonts_init("third_party/fonts");
    return ok;
}

void text_scene(gfx::Canvas& c, int shift) {
    c.fill({0, 0, 640, 360}, gfx::rgb(0x101828));
    c.fill_rounded({20, 20, 300, 80}, 10, gfx::rgb(0x1E4FD2));
    gfx::draw_text(c, gfx::Face::Sans, 18, 30 + shift, 30, "Downloads 42% (1.1 MB/s)", gfx::rgb(0xFFFFFF));
    gfx::draw_text(c, gfx::Face::SansBold, 26, 30, 60, "Grand Theft Auto IV", gfx::with_alpha(gfx::rgb(0xFFD040), 200));
    c.fill({340, 20, 280, 40}, gfx::rgb(0x2A2A2A));
    gfx::draw_text(c, gfx::Face::SansSemiBold, 14, 350, 30, "Details: BLUS30127 · 12.4 GB", gfx::rgb(0x9FB4FF));
    c.push_clip({20, 120, 200, 30});
    gfx::draw_text(c, gfx::Face::Sans, 20, 20 - shift, 122, "A long ticker line that scrolls across its box",
                   gfx::rgb(0xE0E0E0));
    c.pop_clip();
    gfx::draw_text(c, gfx::Face::SansBold, 16, 30, 180, "READY 9", gfx::rgb(0x40FF80));
    gfx::draw_text(c, gfx::Face::Sans, 12, 30, 220, "\xC3\x84\xC3\xB6\xC3\xBC \xD0\x96\xD0\xB8\xD0\xB2 \xCE\xA9", gfx::with_alpha(gfx::rgb(0xFF6060), 128));
}

}

TEST(gpu_text_through_the_atlas_composites_like_the_rasteriser) {
    if (!fonts_ready()) return;
    const int pw = 640, ph = 360;
    for (int shift : {0, 7}) {
        std::vector<uint32_t> cpu((size_t)pw * ph, 0xFF000000u), gpu;
        {
            gfx::Canvas c(cpu.data(), pw, ph, pw, ph);
            text_scene(c, shift);
        }
        FakeRsx rsx;
        {
            gfx::Canvas c(rsx.link, pw, ph, pw, ph);
            text_scene(c, shift);
        }
        rsx.link.publish();
        rsx.draw(gpu, pw, ph);
        CHECK(worst_difference(cpu, gpu) <= 3);
        const gfx::GpuLink::Stats s = rsx.link.take_stats();
        CHECK(s.direct > 80 && rsx.atlas_quads == s.direct && rsx.glyphs > 80 && s.atlas_uploads >= 1 && s.atlas_fallbacks == 0);
        CHECK(rsx.patched >= 1);
        const gfx::DrawList* list = nullptr;
        int index;
        bool fresh;
        list = rsx.exchange.take(&index, &fresh);
        CHECK(list && list->direct_quads() == s.direct);
        if (list) CHECK(list->batches().size() < 20);
    }
}

TEST(gpu_layers_only_keeps_text_in_layers) {
    if (!fonts_ready()) return;
    const int pw = 640, ph = 360;
    std::vector<uint32_t> cpu((size_t)pw * ph, 0xFF000000u), gpu;
    {
        gfx::Canvas c(cpu.data(), pw, ph, pw, ph);
        text_scene(c, 0);
    }
    FakeRsx rsx;
    rsx.link.set_layers_only(true);
    {
        gfx::Canvas c(rsx.link, pw, ph, pw, ph);
        text_scene(c, 0);
    }
    rsx.link.publish();
    rsx.draw(gpu, pw, ph);
    CHECK(worst_difference(cpu, gpu) <= 3);
    const gfx::GpuLink::Stats s = rsx.link.take_stats();
    CHECK(s.direct == 0 && s.atlas_uploads == 0 && s.misses >= 3 && rsx.link.atlas_texture() == gfx::kNoTexture);
}

TEST(gpu_ticker_frames_rasterise_no_layer) {
    if (!fonts_ready()) return;
    const int pw = 640, ph = 360;
    FakeRsx rsx;
    std::vector<uint32_t> out;
    auto frame = [&](int offset) {
        {
            gfx::Canvas c(rsx.link, pw, ph, pw, ph);
            c.fill({0, 0, pw, ph}, gfx::rgb(0x101828));
            c.push_clip({40, 100, 300, 40});
            gfx::draw_text(c, gfx::Face::SansSemiBold, 22, 40 - offset, 104,
                           "Metal Gear Solid 4: Guns of the Patriots", gfx::rgb(0xFFFFFF));
            c.pop_clip();
        }
        rsx.link.publish();
        rsx.draw(out, pw, ph);
        return rsx.link.take_stats();
    };
    const gfx::GpuLink::Stats first = frame(0);
    CHECK(first.misses == 0 && first.raster_px == 0 && first.direct > 10);
    for (int offset = 1; offset <= 3; ++offset) {
        const gfx::GpuLink::Stats next = frame(offset);
        CHECK(next.misses == 0 && next.raster_px == 0 && next.atlas_uploads == 0 && next.direct > 10);
    }
    std::vector<uint32_t> cpu((size_t)pw * ph, 0xFF000000u);
    {
        gfx::Canvas c(cpu.data(), pw, ph, pw, ph);
        c.fill({0, 0, pw, ph}, gfx::rgb(0x101828));
        c.push_clip({40, 100, 300, 40});
        gfx::draw_text(c, gfx::Face::SansSemiBold, 22, 40 - 3, 104, "Metal Gear Solid 4: Guns of the Patriots",
                       gfx::rgb(0xFFFFFF));
        c.pop_clip();
    }
    CHECK(worst_difference(cpu, out) <= 3);
}

TEST(gpu_atlas_resets_once_a_frame_and_frees_the_old_texture_late) {
    const int pw = 1280, ph = 1280;
    static std::vector<uint8_t> big((size_t)120 * 120);
    for (size_t i = 0; i < big.size(); ++i) big[i] = (uint8_t)(i * 13);
    auto scene_many = [&](gfx::Canvas& c, uint64_t first_key, int count) {
        c.fill({0, 0, pw, ph}, gfx::rgb(0x202020));
        for (int i = 0; i < count; ++i)
            c.blend_mask((i % 10) * 124, (i / 10) * 124, big.data(), 120, 120, 120, gfx::rgb(0xFFFFFF),
                         first_key + (uint64_t)i);
    };
    FakeRsx rsx;
    std::vector<uint32_t> out;
    {
        gfx::Canvas c(rsx.link, pw, ph, pw, ph);
        scene_many(c, 1000, 40);
    }
    const gfx::TextureId first_atlas = rsx.link.atlas_texture();
    rsx.link.publish();
    rsx.draw(out, pw, ph);
    gfx::GpuLink::Stats s = rsx.link.take_stats();
    CHECK(s.atlas_resets == 0 && s.direct == 1 + 40 && s.atlas_fallbacks == 0);
    {
        gfx::Canvas c(rsx.link, pw, ph, pw, ph);
        scene_many(c, 5000, 100);
    }
    const gfx::TextureId second_atlas = rsx.link.atlas_texture();
    CHECK(second_atlas && second_atlas != first_atlas && rsx.pool.usable(first_atlas));
    rsx.link.publish();
    rsx.draw(out, pw, ph);
    s = rsx.link.take_stats();
    CHECK(s.atlas_resets == 1 && s.direct + s.atlas_fallbacks == 1 + 100 && s.atlas_fallbacks > 0 && s.misses > 0);
    std::vector<uint32_t> cpu((size_t)pw * ph, 0xFF000000u);
    {
        gfx::Canvas c(cpu.data(), pw, ph, pw, ph);
        scene_many(c, 5000, 100);
    }
    CHECK(worst_difference(cpu, out) <= 3);
    {
        gfx::Canvas c(rsx.link, pw, ph, pw, ph);
        scene_many(c, 5000, 10);
    }
    CHECK(rsx.pool.usable(first_atlas) && rsx.link.atlas_texture() == second_atlas);
    rsx.link.publish();
    rsx.draw(out, pw, ph);
    s = rsx.link.take_stats();
    CHECK(s.atlas_resets == 0 && s.direct == 1 + 10);
    {
        gfx::Canvas c(rsx.link, pw, ph, pw, ph);
        scene_many(c, 5000, 10);
    }
    CHECK(!rsx.pool.usable(first_atlas) && rsx.pool.usable(second_atlas));
    rsx.link.publish();
    rsx.draw(out, pw, ph);
}

namespace {

struct ShapeCase {
    int kind, w, h, radius, thickness;
};

void shape_op(gfx::Canvas& c, const ShapeCase& s, int x, int y, gfx::Color color) {
    switch (s.kind) {
    case 0: c.fill({x, y, s.w, s.h}, color); break;
    case 1: c.fill_vgradient({x, y, s.w, s.h}, color, gfx::with_alpha(gfx::rgb(0x2050A0), 255 - (color >> 24) / 2)); break;
    case 2: c.fill_rounded({x, y, s.w, s.h}, s.radius, color); break;
    case 3: c.stroke_rounded({x, y, s.w, s.h}, s.radius, s.thickness, color); break;
    case 4: c.fill_circle(x + s.radius, y + s.radius, s.radius, color); break;
    default: c.stroke_circle(x + s.radius, y + s.radius, s.radius, s.thickness, color); break;
    }
}

std::vector<ShapeCase> shape_cases() {
    std::vector<ShapeCase> out;
    for (int w : {1, 2, 7, 40, 41}) out.push_back({0, w, w + 3, 0, 0});
    for (int h : {1, 2, 9, 60}) out.push_back({1, 30, h, 0, 0});
    for (const auto& [w, h] : std::vector<std::pair<int, int>>{{40, 30}, {41, 31}, {20, 20}, {21, 9}, {3, 3}, {120, 64}})
        for (int r : {0, 1, 2, 5, std::min(w, h) / 2, 12}) {
            out.push_back({2, w, h, r, 0});
            for (int t : {1, 2, 4, 9}) out.push_back({3, w, h, r, t});
        }
    for (int r : {0, 1, 2, 3, 8, 15, 30, 64}) {
        out.push_back({4, 0, 0, r, 0});
        for (int t : {1, 2, 5, 40}) out.push_back({5, 0, 0, r, t});
    }
    return out;
}

}

TEST(gpu_shapes_composite_like_the_rasteriser) {
    const int pw = 200, ph = 160;
    int worst = 0;
    size_t checked = 0;
    const std::pair<int, int> places[] = {{13, 11}, {-1, -2}, {150, 120}};
    for (const ShapeCase& s : shape_cases())
        for (const auto& place : places)
            for (gfx::Color color : {gfx::rgb(0xF0C040), gfx::with_alpha(gfx::rgb(0x40A0FF), 150)}) {
                const int px = place.first, py = place.second;
                auto draw = [&](gfx::Canvas& c) {
                    c.fill({0, 0, pw, ph}, gfx::rgb(0x182030));
                    c.push_clip({4, 3, pw - 9, ph - 7});
                    shape_op(c, s, px, py, color);
                    c.pop_clip();
                };
                std::vector<uint32_t> cpu((size_t)pw * ph, 0xFF000000u), gpu;
                {
                    gfx::Canvas c(cpu.data(), pw, ph, pw, ph);
                    draw(c);
                }
                FakeRsx rsx;
                {
                    gfx::Canvas c(rsx.link, pw, ph, pw, ph);
                    draw(c);
                }
                rsx.link.publish();
                rsx.draw(gpu, pw, ph);
                const gfx::GpuLink::Stats st = rsx.link.take_stats();
                const int diff = worst_difference(cpu, gpu);
                if (diff > 3)
                    printf("    shape kind %d %dx%d r %d t %d at %d,%d colour %08x differs by %d\n", s.kind, s.w, s.h,
                           s.radius, s.thickness, px, py, color, diff);
                worst = std::max(worst, diff);
                CHECK(st.layers == 0 && st.raster_px == 0 && st.atlas_fallbacks == 0);
                int index;
                bool fresh;
                const gfx::DrawList* list = rsx.exchange.take(&index, &fresh);
                CHECK(list && list->batches().size() <= (s.kind == 1 ? 2u : 1u));
                ++checked;
            }
    CHECK(worst <= 3 && checked > 900);
}

TEST(gpu_shapes_beyond_the_caps_fall_back_to_layers) {
    const int pw = 640, ph = 360;
    auto draw = [](gfx::Canvas& c) {
        c.fill({0, 0, 640, 360}, gfx::rgb(0x101828));
        c.fill_rounded({10, 10, 300, 300}, 140, gfx::with_alpha(gfx::rgb(0x40A0FF), 200));
        c.fill_circle(480, 180, 70, gfx::rgb(0xFFFFFF));
        c.stroke_circle(480, 180, 40, 3, gfx::rgb(0xFF4060));
    };
    std::vector<uint32_t> cpu((size_t)pw * ph, 0xFF000000u), gpu;
    {
        gfx::Canvas c(cpu.data(), pw, ph, pw, ph);
        draw(c);
    }
    FakeRsx rsx;
    {
        gfx::Canvas c(rsx.link, pw, ph, pw, ph);
        draw(c);
    }
    rsx.link.publish();
    rsx.draw(gpu, pw, ph);
    CHECK(worst_difference(cpu, gpu) <= 3);
    const gfx::GpuLink::Stats s = rsx.link.take_stats();
    CHECK(s.layers == 2 && s.shapes == 1 && s.shape_sprites == 1);
}

namespace {

gfx::Rect grown(const gfx::Rect& r, float z) {
    const int w = (int)lroundf(r.w * (1.f + z * 0.12f)), h = (int)lroundf(r.h * (1.f + z * 0.12f));
    return {r.x - (w - r.w) / 2, r.y - (h - r.h) / 2, w, h};
}

void focus_tile(gfx::Canvas& c, const gfx::Rect& r, int dots, bool text) {
    const gfx::Color accent = gfx::rgb(0x3D7BFF);
    c.fill({0, 0, c.width(), c.height()}, gfx::rgb(0x0C1220));
    c.push_clip({0, 60, c.width(), c.height() - 60});
    c.fill_rounded_except({r.x - 14, r.y - 14, r.w + 28, r.h + 28}, 20, gfx::with_alpha(accent, 50),
                          {r.x + 8, r.y + 8, r.w - 16, r.h - 16});
    for (int spread = 21, step = 1; spread >= 3; spread -= 3, ++step)
        c.stroke_rounded({r.x - spread, r.y - spread, r.w + 2 * spread, r.h + 2 * spread}, 14 + spread, 3,
                         gfx::with_alpha(accent, 9 * step));
    c.stroke_rounded({r.x - 7, r.y - 7, r.w + 14, r.h + 14}, 12, 4, gfx::rgb(0xFFFFFF));
    c.fill_rounded(r, 10, gfx::rgb(0x1E2A44));
    c.fill_vgradient({r.x, r.y, r.w, r.h / 3}, gfx::with_alpha(gfx::rgb(0x000000), 0), gfx::with_alpha(gfx::rgb(0), 120));
    c.fill_circle(r.right() - 14, r.y + 14, 9, gfx::rgb(0x30C060));
    c.stroke_circle(r.right() - 14, r.y + 14, 9, 2, gfx::rgb(0xFFFFFF));
    c.fill_rounded({r.x + 10, r.bottom() - 18, r.w - 20, 8}, 4, gfx::with_alpha(gfx::rgb(0xFFFFFF), 60));
    c.fill_rounded({r.x + 10, r.bottom() - 18, (r.w - 20) * 2 / 5, 8}, 4, accent);
    for (int k = 0; k < dots; ++k)
        c.fill_circle(r.x + 30 + k * 12, r.y + r.h / 2, 3 + k % 3, gfx::with_alpha(gfx::rgb(0xFFFFFF), 60 + 19 * k));
    if (text) gfx::draw_text(c, gfx::Face::SansBold, 24, r.x, r.bottom() + 14, "Gran Turismo 5", gfx::rgb(0xFFFFFF));
    c.pop_clip();
}

}

TEST(gpu_focus_zoom_rasterises_no_layer) {
    const int pw = 640, ph = 400;
    const bool text = fonts_ready();
    FakeRsx rsx;
    std::vector<uint32_t> out;
    const gfx::Rect tile{200, 110, 180, 210};
    uint64_t sprites_after_first = 0;
    for (int step = 0; step <= 10; ++step) {
        const float z = step / 10.f;
        {
            gfx::Canvas c(rsx.link, pw, ph, pw, ph);
            focus_tile(c, grown(tile, z), 10, text);
        }
        rsx.link.publish();
        rsx.draw(out, pw, ph);
        const gfx::GpuLink::Stats s = rsx.link.take_stats();
        CHECK(s.layers == 0 && s.raster_px == 0 && s.misses == 0 && s.atlas_fallbacks == 0);
        if (step > 0) sprites_after_first += s.shape_sprites;
        int index;
        bool fresh;
        const gfx::DrawList* list = rsx.exchange.take(&index, &fresh);
        if (list)
            for (const gfx::Batch& b : list->batches())
                CHECK(b.program == gfx::Program::Textured && b.tex == rsx.link.atlas_texture());
        CHECK(list && list->batches().size() == 1);
        if (step == 10) {
            std::vector<uint32_t> cpu((size_t)pw * ph, 0xFF000000u);
            {
                gfx::Canvas c(cpu.data(), pw, ph, pw, ph);
                focus_tile(c, grown(tile, z), 10, text);
            }
            int darker = 0;
            for (size_t i = 0; i < cpu.size(); ++i)
                for (int sh = 0; sh < 24; sh += 8) darker = std::max(darker, (int)((cpu[i] >> sh) & 255) - (int)((out[i] >> sh) & 255));
            CHECK(worst_difference(cpu, out) <= 5 && darker <= 3);
        }
    }
    CHECK(sprites_after_first == 0);
}

TEST(gpu_layers_only_draws_shapes_into_layers) {
    const int pw = 640, ph = 400;
    std::vector<uint32_t> cpu((size_t)pw * ph, 0xFF000000u), gpu;
    {
        gfx::Canvas c(cpu.data(), pw, ph, pw, ph);
        focus_tile(c, {200, 110, 180, 210}, 4, false);
    }
    FakeRsx rsx;
    rsx.link.set_layers_only(true);
    {
        gfx::Canvas c(rsx.link, pw, ph, pw, ph);
        focus_tile(c, {200, 110, 180, 210}, 4, false);
    }
    rsx.link.publish();
    rsx.draw(gpu, pw, ph);
    CHECK(worst_difference(cpu, gpu) <= 3);
    const gfx::GpuLink::Stats s = rsx.link.take_stats();
    CHECK(s.direct == 0 && s.shapes == 0 && s.misses >= 1 && rsx.link.atlas_texture() == gfx::kNoTexture);
}

namespace {

struct Gap {
    int brighter = 0, darker = 0;
};

Gap gap_of(const std::vector<uint32_t>& cpu, const std::vector<uint32_t>& gpu) {
    Gap g;
    for (size_t i = 0; i < cpu.size(); ++i)
        for (int sh = 0; sh < 24; sh += 8) {
            const int d = (int)((gpu[i] >> sh) & 255) - (int)((cpu[i] >> sh) & 255);
            g.brighter = std::max(g.brighter, d);
            g.darker = std::max(g.darker, -d);
        }
    return g;
}

}

namespace {

int coverage_gap(const ShapeCase& s) {
    const int pad = 2, w = s.kind >= 4 ? 2 * s.radius + 1 : s.w, h = s.kind >= 4 ? 2 * s.radius + 1 : s.h;
    const int pw = w + 2 * pad, ph = h + 2 * pad;
    std::vector<uint32_t> cpu((size_t)pw * ph, 0xFF000000u);
    {
        gfx::Canvas c(cpu.data(), pw, ph, pw, ph);
        shape_op(c, s, pad, pad, gfx::rgb(0xFFFFFF));
    }
    float shape[4];
    float cx = pad + w * 0.5f, cy = pad + h * 0.5f;
    if (s.kind >= 4) {
        shape[0] = shape[1] = shape[2] = s.radius - 0.5f;
        shape[3] = s.kind == 5 ? (float)s.thickness : gfx::GpuLink::kShapeSolid;
    } else {
        const int radius = std::min(s.radius, std::min(s.w, s.h) / 2);
        shape[0] = s.w * 0.5f;
        shape[1] = s.h * 0.5f;
        shape[2] = (float)radius;
        shape[3] = s.kind == 3 ? (float)s.thickness : gfx::GpuLink::kShapeSolid;
    }
    int worst = 0;
    for (int y = 0; y < ph; ++y)
        for (int x = 0; x < pw; ++x) {
            const int want = (int)lroundf(shape_coverage(x + 0.5f - cx, y + 0.5f - cy, shape) * 255);
            worst = std::max(worst, abs(want - (int)(cpu[(size_t)y * pw + x] & 255)));
        }
    return worst;
}

bool program_shape(const ShapeCase& s) {
    const int radius = std::min(s.radius, std::min(s.w, s.h) / 2);
    switch (s.kind) {
    case 2: return radius > 0;
    case 3: return radius > 0 && s.thickness > 0 && s.thickness < radius;
    case 4: return s.radius > 0;
    case 5: return s.radius > 0 && s.thickness > 0;
    default: return false;
    }
}

}

TEST(gpu_shape_program_reference_matches_the_rasteriser) {
    int worst = 0;
    size_t checked = 0;
    for (const ShapeCase& s : shape_cases()) {
        if (!program_shape(s)) continue;
        const int gap = coverage_gap(s);
        if (gap > 2)
            printf("    kind %d %dx%d r %d t %d: coverage differs by %d\n", s.kind, s.w, s.h, s.radius, s.thickness, gap);
        worst = std::max(worst, gap);
        ++checked;
    }
    for (int r : {65, 90, 128, 200})
        for (const ShapeCase& s : {ShapeCase{2, 2 * r + 30, 2 * r, r, 0}, ShapeCase{3, 2 * r + 30, 2 * r, r, 3},
                                   ShapeCase{4, 0, 0, r, 0}, ShapeCase{5, 0, 0, r, 4}}) {
            const int gap = coverage_gap(s);
            if (gap > 2)
                printf("    kind %d %dx%d r %d t %d: coverage differs by %d\n", s.kind, s.w, s.h, s.radius, s.thickness,
                       gap);
            worst = std::max(worst, gap);
            ++checked;
        }
    printf("    %zu shapes, worst %d\n", checked, worst);
    CHECK(worst <= 2 && checked > 100);
}

TEST(gpu_shape_program_composites_like_the_rasteriser) {
    const int pw = 200, ph = 160;
    int worst = 0;
    size_t checked = 0, by_program = 0;
    const std::pair<int, int> places[] = {{13, 11}, {-1, -2}, {150, 120}};
    for (const ShapeCase& s : shape_cases())
        for (const auto& place : places)
            for (gfx::Color color : {gfx::rgb(0xF0C040), gfx::with_alpha(gfx::rgb(0x40A0FF), 150)}) {
                const int px = place.first, py = place.second;
                auto draw = [&](gfx::Canvas& c) {
                    c.fill({0, 0, pw, ph}, gfx::rgb(0x182030));
                    c.push_clip({4, 3, pw - 9, ph - 7});
                    shape_op(c, s, px, py, color);
                    c.pop_clip();
                };
                std::vector<uint32_t> cpu((size_t)pw * ph, 0xFF000000u), gpu;
                {
                    gfx::Canvas c(cpu.data(), pw, ph, pw, ph);
                    draw(c);
                }
                FakeRsx rsx;
                rsx.link.set_shape_program(true);
                {
                    gfx::Canvas c(rsx.link, pw, ph, pw, ph);
                    draw(c);
                }
                rsx.link.publish();
                rsx.draw(gpu, pw, ph);
                const gfx::GpuLink::Stats st = rsx.link.take_stats();
                const int diff = worst_difference(cpu, gpu);
                if (diff > 3)
                    printf("    shape kind %d %dx%d r %d t %d at %d,%d colour %08x differs by %d\n", s.kind, s.w, s.h,
                           s.radius, s.thickness, px, py, color, diff);
                worst = std::max(worst, diff);
                CHECK(st.layers == 0 && st.raster_px == 0);
                const bool program = program_shape(s);
                CHECK(program == (st.shape_quads > 0) || (program && rsx.shape_quads == 0));
                if (program) {
                    CHECK(st.shape_sprites == 0 && st.shape_quads <= (s.kind == 3 ? 8u : s.kind == 2 ? 4u : 1u));
                    by_program += rsx.shape_quads;
                }
                int index;
                bool fresh;
                const gfx::DrawList* list = rsx.exchange.take(&index, &fresh);
                CHECK(list && list->batches().size() <= (s.kind == 1 ? 2u : program ? 2u : 1u));
                ++checked;
            }
    CHECK(worst <= 3 && checked > 900 && by_program > 400);
}

TEST(gpu_shape_program_draws_shapes_past_the_sprite_caps) {
    const int pw = 640, ph = 360;
    auto draw = [](gfx::Canvas& c) {
        c.fill({0, 0, 640, 360}, gfx::rgb(0x101828));
        c.fill_rounded({10, 10, 300, 300}, 140, gfx::with_alpha(gfx::rgb(0x40A0FF), 200));
        c.stroke_rounded({20, 20, 600, 320}, 150, 6, gfx::rgb(0xF0C040));
        c.fill_circle(480, 180, 70, gfx::rgb(0xFFFFFF));
        c.stroke_circle(480, 180, 40, 3, gfx::rgb(0xFF4060));
    };
    std::vector<uint32_t> cpu((size_t)pw * ph, 0xFF000000u), gpu;
    {
        gfx::Canvas c(cpu.data(), pw, ph, pw, ph);
        draw(c);
    }
    FakeRsx rsx;
    rsx.link.set_shape_program(true);
    {
        gfx::Canvas c(rsx.link, pw, ph, pw, ph);
        draw(c);
    }
    rsx.link.publish();
    rsx.draw(gpu, pw, ph);
    const Gap g = gap_of(cpu, gpu);
    printf("    big shapes: %d brighter, %d darker\n", g.brighter, g.darker);
    CHECK(g.brighter <= 4 && g.darker <= 2);
    const gfx::GpuLink::Stats s = rsx.link.take_stats();
    CHECK(s.layers == 0 && s.shapes == 4 && s.shape_quads == 14 && s.shape_sprites == 0 && rsx.shape_quads == 14);
}

namespace {

gfx::Image soft_cover(int w, int h) {
    gfx::Image img = picture(w, h);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const uint32_t a = 255 - (uint32_t)((x * 7 + y * 3) % 64);
            img.px[(size_t)y * w + x] = (a << 24) | (uint32_t)((x * 5) & 255) << 16 | (uint32_t)((y * 3) & 255) << 8 | 0x40;
        }
    img.opaque = false;
    return img;
}

}

TEST(gpu_shape_program_draws_rounded_covers_as_one_quad) {
    const int pw = 400, ph = 260;
    gfx::Image opaque = picture(120, 160, 0xFFC08030u);
    for (int y = 0; y < 160; ++y)
        for (int x = 0; x < 120; ++x) opaque.px[(size_t)y * 120 + x] = 0xFF000000u | (uint32_t)(x * 2) << 16 | (uint32_t)y << 8 | 0x30;
    const gfx::Image soft = soft_cover(90, 61), tiny = picture(5, 5, 0xFFFFFFFFu);
    auto draw = [&](gfx::Canvas& c) {
        c.fill({0, 0, pw, ph}, gfx::rgb(0x223344));
        c.draw_image_rounded(opaque, 10, 10, 14);
        c.push_clip({140, 20, 200, 50});
        c.draw_image_rounded(soft, 150, 0, 30);
        c.pop_clip();
        c.draw_image_rounded(soft, 300, 180, 200);
        c.draw_image_rounded(tiny, 200, 200, 1);
        c.draw_image_rounded(opaque, -40, 150, 9);
    };
    std::vector<uint32_t> cpu((size_t)pw * ph, 0xFF000000u), off, on;
    {
        gfx::Canvas c(cpu.data(), pw, ph, pw, ph);
        draw(c);
    }
    FakeRsx layers;
    {
        gfx::Canvas c(layers.link, pw, ph, pw, ph);
        draw(c);
    }
    layers.link.publish();
    layers.draw(off, pw, ph);
    const gfx::GpuLink::Stats before = layers.link.take_stats();
    CHECK(before.layers >= 5 && before.rounded_pictures == 0 && layers.rounded_pictures == 0);
    FakeRsx rsx;
    rsx.link.set_shape_program(true);
    {
        gfx::Canvas c(rsx.link, pw, ph, pw, ph);
        draw(c);
    }
    rsx.link.publish();
    rsx.draw(on, pw, ph);
    const gfx::GpuLink::Stats s = rsx.link.take_stats();
    CHECK(s.layers == 0 && s.raster_px == 0 && s.rounded_pictures == 5 && rsx.rounded_pictures == 5);
    CHECK(worst_difference(cpu, on) <= 3 && worst_difference(off, on) <= 3);
    int index;
    bool fresh;
    const gfx::DrawList* list = rsx.exchange.take(&index, &fresh);
    size_t rounded = 0;
    for (const gfx::Batch& b : list->batches()) rounded += b.program == gfx::Program::TexturedRounded ? b.count : 0;
    CHECK(rounded == 5);
}

TEST(gpu_shape_program_keeps_the_draw_order) {
    const int pw = 640, ph = 360;
    const gfx::Image cover = picture(92, 96, 0xFFC08030u), icon = transparent_icon();
    auto draw = [&](gfx::Canvas& c, int shift) {
        scene(c, shift, cover, icon, gfx::rgb(0x40A0FF));
        c.draw_image_rounded(cover, 520, 230, 20);
        c.fill_rounded({500, 240, 120, 40}, 12, gfx::with_alpha(gfx::rgb(0xFF3060), 140));
        c.stroke_circle(560, 270, 30, 5, gfx::with_alpha(gfx::rgb(0x30FF60), 160));
        c.draw_image_rounded(cover, 540, 250, 10);
        c.fill_circle(570, 280, 12, gfx::with_alpha(gfx::rgb(0xFFFFFF), 120));
    };
    for (int shift : {0, 7}) {
        std::vector<uint32_t> cpu((size_t)pw * ph, 0xFF000000u), off, on;
        {
            gfx::Canvas c(cpu.data(), pw, ph, pw, ph);
            draw(c, shift);
        }
        FakeRsx before;
        {
            gfx::Canvas c(before.link, pw, ph, pw, ph);
            draw(c, shift);
        }
        before.link.publish();
        before.draw(off, pw, ph);
        FakeRsx rsx;
        rsx.link.set_shape_program(true);
        {
            gfx::Canvas c(rsx.link, pw, ph, pw, ph);
            draw(c, shift);
        }
        rsx.link.publish();
        rsx.draw(on, pw, ph);
        const Gap to_cpu = gap_of(cpu, on), to_off = gap_of(off, on);
        printf("    order scene: %d/%d to the CPU, %d/%d to flag off\n", to_cpu.brighter, to_cpu.darker, to_off.brighter,
               to_off.darker);
        CHECK(to_cpu.brighter <= 4 && to_cpu.darker <= 2 && to_off.brighter <= 4 && to_off.darker <= 2);
        const gfx::GpuLink::Stats s = rsx.link.take_stats();
        CHECK(s.rounded_pictures == 3 && rsx.rounded_pictures == 3 && rsx.shape_quads >= 14);
        int index;
        bool fresh;
        const gfx::DrawList* list = rsx.exchange.take(&index, &fresh);
        const gfx::Program last = list->batches().back().program;
        CHECK(list->quads().back().op == gfx::Op::Circle && last == gfx::Program::Shape);
    }
}

TEST(gpu_shape_vertices_carry_the_shape) {
    gfx::Quad q;
    q.op = gfx::Op::RoundedFill;
    q.r = {10, 20, 30, 40};
    q.color = 0xFFFFFFFFu;
    q.program = gfx::Program::Shape;
    q.shape[0] = 15;
    q.shape[1] = 20;
    q.shape[2] = 6;
    q.shape[3] = 2;
    gfx::ShapeVertex v[4];
    gfx::quad_shape_vertices(q, v);
    CHECK(v[0].base.x == 10 && v[2].base.y == 60 && v[0].base.u == -15 && v[1].base.u == 15 && v[0].base.v == -20 &&
          v[3].base.v == 20 && v[2].base.u == 15 && v[2].base.v == 20);
    for (const auto& x : v) CHECK(x.shape[0] == 15 && x.shape[1] == 20 && x.shape[2] == 6 && x.shape[3] == 2);
    gfx::Quad p;
    p.op = gfx::Op::ImageRounded;
    p.r = {0, 0, 8, 8};
    p.i[0] = 3;
    p.tex = 7;
    p.program = gfx::Program::TexturedRounded;
    p.shape[2] = 3;
    gfx::quad_shape_vertices(p, v);
    CHECK(v[0].base.u == 0 && v[2].base.u == 1 && v[2].base.v == 1 && v[0].base.rgba[3] == 255 && v[0].shape[2] == 3);
    gfx::DrawList list;
    list.reset(100, 100, 100, 100);
    list.add(p, p.r);
    CHECK(list.quads()[0].program == gfx::Program::TexturedRounded);
    CHECK(gfx::shape_program(gfx::Program::Shape) && gfx::shape_program(gfx::Program::TexturedRounded) &&
          !gfx::shape_program(gfx::Program::Textured));
}

TEST(gpu_shape_program_focus_zoom_rasterises_no_layer) {
    const int pw = 640, ph = 400;
    const bool text = fonts_ready();
    FakeRsx rsx;
    rsx.link.set_shape_program(true);
    std::vector<uint32_t> out;
    const gfx::Rect tile{200, 110, 180, 210};
    size_t most_batches = 0;
    for (int step = 0; step <= 10; ++step) {
        const float z = step / 10.f;
        {
            gfx::Canvas c(rsx.link, pw, ph, pw, ph);
            focus_tile(c, grown(tile, z), 10, text);
        }
        rsx.link.publish();
        rsx.draw(out, pw, ph);
        const gfx::GpuLink::Stats s = rsx.link.take_stats();
        CHECK(s.layers == 0 && s.raster_px == 0 && s.shape_sprites == 0 && s.shape_quads >= 25);
        int index;
        bool fresh;
        const gfx::DrawList* list = rsx.exchange.take(&index, &fresh);
        if (list) most_batches = std::max(most_batches, list->batches().size());
        if (step == 10) {
            std::vector<uint32_t> cpu((size_t)pw * ph, 0xFF000000u);
            {
                gfx::Canvas c(cpu.data(), pw, ph, pw, ph);
                focus_tile(c, grown(tile, z), 10, text);
            }
            const Gap g = gap_of(cpu, out);
            printf("    focus tile: %zu batches at most, %d brighter, %d darker\n", most_batches, g.brighter, g.darker);
            CHECK(g.brighter <= 5 && g.darker <= 3);
        }
    }
    CHECK(most_batches <= 4);
}

namespace {

gfx::Image small_art(int seed) {
    gfx::Image img;
    img.w = 32;
    img.h = 18;
    img.px.resize(32 * 18);
    for (int y = 0; y < 18; ++y)
        for (int x = 0; x < 32; ++x) {
            const bool hard = ((x + y + seed) % 5) == 0;
            const uint32_t r = hard ? 255 : (uint32_t)(x * 8 + seed * 40) & 255, g = hard ? 0 : (uint32_t)(y * 14) & 255,
                           b = (uint32_t)((x ^ y) * 9 + seed * 70) & 255;
            img.px[(size_t)y * 32 + x] = 0xFF000000u | r << 16 | g << 8 | b;
        }
    return img;
}

void backdrop_on_gpu(FakeRsx& rsx, std::vector<uint32_t>& out, int pw, int ph, const gfx::Image& from, const gfx::Image& to, int part) {
    rsx.linear_pictures = true;
    {
        gfx::Canvas c(rsx.link, pw, ph, pw * 720 / ph, 720);
        if (!from.empty()) ui::detail::backdrop::draw_art(c, from, 255);
        ui::detail::backdrop::draw_art(c, to, part);
    }
    rsx.link.publish();
    rsx.draw(out, pw, ph);
}

}

TEST(backdrop_on_the_gpu_matches_the_worker_bake) {
    const gfx::Color themes[][2] = {{gfx::rgb(0x1B1D26), gfx::rgb(0x0A0B10)}, {gfx::rgb(0x3A1E14), gfx::rgb(0x120806)},
                                    {gfx::rgb(0x2E6DB0), gfx::rgb(0x0B1E3C)}};
    const int sizes[][2] = {{1280, 720}, {1920, 1080}, {720, 480}};
    const gfx::Image a = small_art(0);
    for (const auto& size : sizes)
        for (const auto& theme : themes) {
            const int pw = size[0], ph = size[1];
            const gfx::Image want = ui::detail::backdrop::compose(a, theme[0], theme[1], pw, ph);
            const gfx::Image tinted = ui::detail::backdrop::tint(a, theme[0], theme[1], ph);
            CHECK(tinted.w == 32 && tinted.h == 18 && tinted.opaque);
            FakeRsx rsx;
            std::vector<uint32_t> got;
            backdrop_on_gpu(rsx, got, pw, ph, gfx::Image(), tinted, 255);
            CHECK(worst_difference(want.px, got) <= 3);
            const gfx::GpuLink::Stats s = rsx.link.take_stats();
            CHECK(s.layers == 0 && s.pictures == 1 && s.copied_bytes == (uint64_t)gfx::texture_pitch(32) * 18);
            FakeRsx shaped;
            shaped.link.set_shape_program(true);
            std::vector<uint32_t> with_shapes;
            backdrop_on_gpu(shaped, with_shapes, pw, ph, gfx::Image(), tinted, 255);
            CHECK(worst_difference(got, with_shapes) == 0 && shaped.shape_quads == 0);
        }
}

TEST(backdrop_on_the_gpu_cross_fades_like_two_bakes) {
    const gfx::Color top = gfx::rgb(0x1B1D26), bottom = gfx::rgb(0x0A0B10);
    const int pw = 1280, ph = 720;
    const gfx::Image a = small_art(0), b = small_art(3);
    const gfx::Image from = ui::detail::backdrop::compose(a, top, bottom, pw, ph);
    const gfx::Image to = ui::detail::backdrop::compose(b, top, bottom, pw, ph);
    const gfx::Image tinted_a = ui::detail::backdrop::tint(a, top, bottom, ph),
                     tinted_b = ui::detail::backdrop::tint(b, top, bottom, ph);
    for (int part : {0, 40, 128, 200, 255}) {
        std::vector<uint32_t> want(from.px.size());
        for (size_t i = 0; i < want.size(); ++i) {
            uint32_t v = 0xFF000000u;
            for (int sh = 0; sh < 24; sh += 8) {
                const int x = (from.px[i] >> sh) & 255, y = (to.px[i] >> sh) & 255;
                v |= (uint32_t)((x * (255 - part) + y * part + 127) / 255) << sh;
            }
            want[i] = v;
        }
        FakeRsx rsx;
        std::vector<uint32_t> got;
        backdrop_on_gpu(rsx, got, pw, ph, tinted_a, tinted_b, part);
        CHECK(worst_difference(want, got) <= (part == 0 || part == 255 ? 3 : 4));
    }
}

TEST(gpu_batches_only_final_quads_and_preserves_clips) {
    FakeRsx rsx;
    {
        gfx::Canvas c(rsx.link, 320, 180, 320, 180);
        c.push_clip({20, 30, 80, 60});
        c.fill_vgradient({0, 0, 200, 100}, gfx::rgb(0), gfx::rgb(0xFFFFFF));
        c.fill({30, 40, 10, 10}, gfx::rgb(1));
        c.fill({0, 0, 10, 10}, gfx::rgb(2));
        c.pop_clip();
        c.fill({0, 0, 10, 10}, gfx::rgb(3));
        CHECK(c.list().quads().size() == 3);
        CHECK(c.list().batches().empty());
    }
    rsx.link.publish();
    int index;
    bool fresh;
    const auto* list = rsx.exchange.take(&index, &fresh);
    CHECK(list && fresh && list->batches().size() == 2);
    if (!list || list->batches().size() != 2) return;
    const auto& first = list->batches()[0];
    CHECK(first.clip.x == 20 && first.clip.y == 30 && first.clip.w == 80 && first.clip.h == 60);
    CHECK(list->quads().front().r.y == 0 && list->quads().front().r.h == 100);
    CHECK(list->batches()[1].clip_index == 0 && list->batches()[1].count == 1);
}
