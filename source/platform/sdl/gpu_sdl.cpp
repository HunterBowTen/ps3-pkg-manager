#include "platform/sdl/gpu_sdl.h"

#define SDL_MAIN_HANDLED
#include <SDL.h>

#include <stdio.h>
#include <stdlib.h>

#include <algorithm>
#include <chrono>
#include <unordered_map>
#include <vector>

#include "core/log.h"
#include "core/redraw.h"
#include "gfx/draw_list.h"
#include "gfx/gpu.h"

namespace platform::sdl::gpu {

namespace {

constexpr uint32_t kStagingBytes = 64u << 20;
constexpr uint64_t kTextureBudget = 256ull << 20;
constexpr uint64_t kUploadBudget = 32ull << 20;

uint32_t straight(uint32_t c) {
    const uint32_t a = c >> 24;
    if (a == 255 || a == 0) return a ? c : 0;
    auto ch = [&](int sh) { return std::min<uint32_t>(255, (((c >> sh) & 255) * 255 + a / 2) / a) << sh; };
    return (a << 24) | ch(16) | ch(8) | ch(0);
}

uint64_t now_us() {
    return (uint64_t)std::chrono::duration_cast<std::chrono::microseconds>(
               std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

SDL_BlendMode premultiplied() {
    return SDL_ComposeCustomBlendMode(SDL_BLENDFACTOR_ONE, SDL_BLENDFACTOR_ONE_MINUS_SRC_ALPHA, SDL_BLENDOPERATION_ADD,
                                      SDL_BLENDFACTOR_ONE, SDL_BLENDFACTOR_ONE_MINUS_SRC_ALPHA,
                                      SDL_BLENDOPERATION_ADD);
}

struct Textures final : gfx::TextureMemory {
    struct Entry {
        SDL_Texture* texture = nullptr;
        gfx::TextureId id = gfx::kNoTexture;
    };
    std::unordered_map<uint32_t, Entry> entries;
    uint32_t next = 0;

    bool alloc(uint32_t, uint32_t* offset) override {
        do {
            ++next;
        } while (next == 0 || entries.count(next));
        entries[next] = Entry();
        *offset = next;
        return true;
    }
    void free(uint32_t offset) override {
        auto it = entries.find(offset);
        if (it == entries.end()) return;
        if (it->second.texture) SDL_DestroyTexture(it->second.texture);
        entries.erase(it);
    }
};

SDL_Renderer* g_renderer = nullptr;
SDL_BlendMode g_blend = SDL_BLENDMODE_BLEND;
bool g_straight = false;
bool g_tile = false;
constexpr int kTile = 256;
std::vector<uint32_t> g_unpremultiplied;
Textures g_textures;
std::vector<uint8_t> g_staging_memory;
gfx::StagingRing g_staging;
gfx::TexturePool* g_pool = nullptr;
gfx::ListExchange g_exchange;
gfx::GpuLink* g_link = nullptr;

const gfx::DrawList* g_list = nullptr;
uint32_t g_frame = 0;
bool g_left_out = false;

std::vector<SDL_Vertex> g_vertices;
std::vector<int> g_indices;

uint64_t g_report_at = 0;
uint32_t g_frames = 0, g_lists = 0, g_quads = 0, g_direct = 0, g_batches = 0, g_skipped = 0, g_failed = 0;
uint64_t g_draw_sum_us = 0, g_draw_max_us = 0, g_uploads = 0, g_upload_bytes = 0, g_upload_us = 0;
uint64_t g_patches = 0, g_patch_bytes = 0;
uint32_t g_atlas_late = 0;

SDL_Vertex sdl_vertex(const gfx::Quad& q, const gfx::Vertex& v, int k) {
    SDL_Vertex o;
    o.position = {v.x, v.y};
    o.color = {v.rgba[0], v.rgba[1], v.rgba[2], v.rgba[3]};
    o.tex_coord = {v.u, v.v};
    if (g_straight) {
        uint32_t c;
        if (q.op == gfx::Op::Image || q.op == gfx::Op::ImageRounded)
            c = ((uint32_t)std::min(255, std::max(0, q.i[0])) << 24) | 0xFFFFFFu;
        else if (q.op == gfx::Op::Clear)
            c = 0xFF000000u | q.color;
        else
            c = k >= 2 && q.op == gfx::Op::Gradient ? q.color2 : q.color;
        o.color = {(uint8_t)(c >> 16), (uint8_t)(c >> 8), (uint8_t)c, (uint8_t)(c >> 24)};
    }
    return o;
}

void add_quad(const SDL_Vertex& a, const SDL_Vertex& b, const SDL_Vertex& c, const SDL_Vertex& d) {
    const int base = (int)g_vertices.size();
    g_vertices.push_back(a);
    g_vertices.push_back(b);
    g_vertices.push_back(c);
    g_vertices.push_back(d);
    const int i[6] = {base, base + 1, base + 2, base, base + 2, base + 3};
    g_indices.insert(g_indices.end(), i, i + 6);
}

void add_tiles(const SDL_Vertex o[4], int nx, int ny) {
    auto at = [&](int ix, int iy) {
        const float fx = (float)ix / nx, fy = (float)iy / ny;
        SDL_Vertex v = o[0];
        v.position = {o[0].position.x + (o[1].position.x - o[0].position.x) * fx,
                      o[0].position.y + (o[3].position.y - o[0].position.y) * fy};
        v.tex_coord = {o[0].tex_coord.x + (o[1].tex_coord.x - o[0].tex_coord.x) * fx,
                       o[0].tex_coord.y + (o[3].tex_coord.y - o[0].tex_coord.y) * fy};
        auto mix = [&](uint8_t top, uint8_t bottom) { return (uint8_t)(top + (bottom - top) * fy + 0.5f); };
        v.color = {mix(o[0].color.r, o[3].color.r), mix(o[0].color.g, o[3].color.g), mix(o[0].color.b, o[3].color.b),
                   mix(o[0].color.a, o[3].color.a)};
        return v;
    };
    for (int iy = 0; iy < ny; ++iy)
        for (int ix = 0; ix < nx; ++ix) add_quad(at(ix, iy), at(ix + 1, iy), at(ix + 1, iy + 1), at(ix, iy + 1));
}

size_t upload(uint32_t frame) {
    const uint32_t done = frame - 1;
    g_pool->collect(done);
    if (g_list)
        for (const gfx::Batch& b : g_list->batches())
            if (b.tex) g_pool->touch(b.tex, frame);
    std::vector<gfx::TexturePool::Upload> ups;
    g_pool->uploads(frame, done, kUploadBudget, ups);
    const uint64_t t0 = ups.empty() ? 0 : now_us();
    for (const auto& u : ups) {
        auto it = g_textures.entries.find(u.offset);
        if (it == g_textures.entries.end()) continue;
        SDL_Texture* t =
            SDL_CreateTexture(g_renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, (int)u.w, (int)u.h);
        const void* pixels = g_staging.at(u.staging);
        int pitch = (int)u.pitch;
        if (g_straight) {
            g_unpremultiplied.resize((size_t)u.w * u.h);
            for (uint32_t y = 0; y < u.h; ++y) {
                const uint32_t* row = (const uint32_t*)(g_staging.at(u.staging) + (size_t)y * u.pitch);
                for (uint32_t x = 0; x < u.w; ++x) g_unpremultiplied[(size_t)y * u.w + x] = straight(row[x]);
            }
            pixels = g_unpremultiplied.data();
            pitch = (int)u.w * 4;
        }
        if (!t || SDL_UpdateTexture(t, nullptr, pixels, pitch) != 0) {
            if (g_failed++ % 60 == 0) LOG("sdl gpu: a %ux%u texture failed: %s", u.w, u.h, SDL_GetError());
            if (t) SDL_DestroyTexture(t);
            g_pool->release(u.id);
            continue;
        }
        SDL_SetTextureBlendMode(t, g_blend);
        SDL_SetTextureScaleMode(t, SDL_ScaleModeLinear);
        it->second = {t, u.id};
        ++g_uploads;
        g_upload_bytes += (uint64_t)u.pitch * u.h;
    }
    std::vector<gfx::TexturePool::Patch> patches;
    g_pool->updates(frame, patches);
    for (const auto& p : patches) {
        const gfx::TexturePool::Texture* tex = g_pool->use(p.id, frame);
        auto it = tex ? g_textures.entries.find(tex->offset) : g_textures.entries.end();
        if (it == g_textures.entries.end() || !it->second.texture) continue;
        const void* pixels = g_staging.at(p.staging);
        int pitch = (int)p.staging_pitch;
        if (g_straight) {
            g_unpremultiplied.resize((size_t)p.w * p.h);
            for (uint32_t y = 0; y < p.h; ++y) {
                const uint32_t* row = (const uint32_t*)(g_staging.at(p.staging) + (size_t)y * p.staging_pitch);
                for (uint32_t x = 0; x < p.w; ++x) g_unpremultiplied[(size_t)y * p.w + x] = straight(row[x]);
            }
            pixels = g_unpremultiplied.data();
            pitch = (int)p.w * 4;
        }
        const SDL_Rect r{(int)p.x, (int)p.y, (int)p.w, (int)p.h};
        if (SDL_UpdateTexture(it->second.texture, &r, pixels, pitch) != 0 && g_failed++ % 60 == 0)
            LOG("sdl gpu: an atlas update failed: %s", SDL_GetError());
        ++g_patches;
        g_patch_bytes += (uint64_t)p.staging_pitch * p.h;
    }
    if (g_list && g_pool->applied_serial() < g_list->atlas_serial()) ++g_atlas_late;
    if (t0) g_upload_us += now_us() - t0;
    return ups.size() + patches.size();
}

void draw(SDL_Texture* target, uint32_t frame) {
    const uint64_t t0 = now_us();
    SDL_SetRenderTarget(g_renderer, target);
    SDL_RenderSetClipRect(g_renderer, nullptr);
    int tw = 0, th = 0;
    SDL_QueryTexture(target, nullptr, nullptr, &tw, &th);
    g_left_out = false;
    if (!g_list || g_list->pixel_width() != tw || g_list->pixel_height() != th) {
        SDL_SetRenderDrawBlendMode(g_renderer, SDL_BLENDMODE_NONE);
        SDL_SetRenderDrawColor(g_renderer, 0, 0, 0, 255);
        SDL_RenderClear(g_renderer);
    } else {
        SDL_SetRenderDrawBlendMode(g_renderer, g_blend);
        const auto& quads = g_list->quads();
        gfx::Rect clip{-1, -1, -1, -1};
        uint32_t drawn = 0;
        for (const gfx::Batch& b : g_list->batches()) {
            SDL_Texture* texture = nullptr;
            if (b.tex) {
                const gfx::TexturePool::Texture* t = g_pool->use(b.tex, frame);
                auto it = t ? g_textures.entries.find(t->offset) : g_textures.entries.end();
                if (it == g_textures.entries.end() || !it->second.texture) {
                    ++g_skipped;
                    g_left_out = true;
                    continue;
                }
                texture = it->second.texture;
            } else if (b.program != gfx::Program::Solid) {
                continue;
            }
            if (b.clip.x != clip.x || b.clip.y != clip.y || b.clip.w != clip.w || b.clip.h != clip.h) {
                const SDL_Rect r{b.clip.x, b.clip.y, b.clip.w, b.clip.h};
                SDL_RenderSetClipRect(g_renderer, &r);
                clip = b.clip;
            }
            g_vertices.clear();
            g_indices.clear();
            for (uint32_t n = 0; n < b.count; ++n) {
                const gfx::Quad& q = quads[b.first + n];
                gfx::Vertex v[4];
                gfx::quad_vertices(q, v);
                SDL_Vertex o[4];
                for (int k = 0; k < 4; ++k) o[k] = sdl_vertex(q, v[k], k);
                const int w = q.r.w, h = q.r.h;
                if (texture && g_tile && (w > kTile || h > kTile))
                    add_tiles(o, (w + kTile - 1) / kTile, (h + kTile - 1) / kTile);
                else
                    add_quad(o[0], o[1], o[2], o[3]);
            }
            if (SDL_RenderGeometry(g_renderer, texture, g_vertices.data(), (int)g_vertices.size(), g_indices.data(),
                                   (int)g_indices.size()) != 0 &&
                g_failed++ % 60 == 0)
                LOG("sdl gpu: SDL_RenderGeometry failed: %s", SDL_GetError());
            ++drawn;
        }
        g_batches = drawn;
        g_quads = (uint32_t)quads.size();
        g_direct = g_list->direct_quads();
    }
    SDL_RenderSetClipRect(g_renderer, nullptr);
    SDL_SetRenderTarget(g_renderer, nullptr);
    ++g_frames;
    const uint64_t took = now_us() - t0;
    g_draw_sum_us += took;
    if (took > g_draw_max_us) g_draw_max_us = took;
}

void report() {
    if (!lib::log_debug()) return;
    const uint64_t now = now_us();
    if (!g_report_at) g_report_at = now + 10000000;
    if (now < g_report_at) return;
    g_report_at = now + 10000000;
    const gfx::TexturePool::Stats s = g_pool->stats();
    LOG("sdl gpu: %u frames, %u new lists; last list %u quads (%u direct) in %u draws; drawing %.2f ms avg, %.2f ms max; "
        "uploads %llu (%llu KB, %.1f ms); textures %u (%llu MB), %u waiting, %llu evicted in all, %llu refused; "
        "atlas patches %llu (%llu KB), %u frames before their atlas; "
        "staging %u KB used; %u draws left out (not uploaded yet)",
        (unsigned)g_frames, (unsigned)g_lists, (unsigned)g_quads, (unsigned)g_direct, (unsigned)g_batches,
        g_frames ? g_draw_sum_us / 1000.0 / g_frames : 0.0, g_draw_max_us / 1000.0, (unsigned long long)g_uploads,
        (unsigned long long)(g_upload_bytes >> 10), g_upload_us / 1000.0, (unsigned)s.resident,
        (unsigned long long)(s.bytes >> 20), (unsigned)s.pending, (unsigned long long)s.evictions,
        (unsigned long long)s.refused, (unsigned long long)g_patches, (unsigned long long)(g_patch_bytes >> 10),
        (unsigned)g_atlas_late, (unsigned)(g_staging.used() >> 10), (unsigned)g_skipped);
    const gfx::GpuLink::Stats st = g_link->take_stats();
    LOG("sdl gpu ui: %llu frames recorded; layers %llu (%llu from the cache, %llu rasterised: %llu K pixels, "
        "%.1f ms), %llu plain fills, %llu pictures; %llu KB copied to staging; %llu left out; cache %llu layers, "
        "%llu MB; %llu direct quads (%.1f a list); atlas %llu uploads (%llu KB), %llu resets, %llu glyphs in layers; %llu shapes from %llu new sprites",
        (unsigned long long)st.frames, (unsigned long long)st.layers, (unsigned long long)st.hits,
        (unsigned long long)st.misses, (unsigned long long)(st.raster_px / 1000), st.raster_us / 1000.0,
        (unsigned long long)st.solids, (unsigned long long)st.pictures, (unsigned long long)(st.copied_bytes >> 10),
        (unsigned long long)st.owed, (unsigned long long)st.cached, (unsigned long long)(st.cached_bytes >> 20),
        (unsigned long long)st.direct, st.frames ? (double)st.direct / st.frames : 0.0,
        (unsigned long long)st.atlas_uploads, (unsigned long long)(st.atlas_bytes >> 10),
        (unsigned long long)st.atlas_resets, (unsigned long long)st.atlas_fallbacks, (unsigned long long)st.shapes,
                (unsigned long long)st.shape_sprites);
    if (st.misses) LOG("sdl gpu ui: costliest layers made: %s", g_link->take_miss_report().c_str());
    g_frames = g_lists = g_skipped = 0;
    g_draw_sum_us = g_draw_max_us = g_uploads = g_upload_bytes = g_upload_us = 0;
    g_patches = g_patch_bytes = 0;
    g_atlas_late = 0;
}

bool probe(SDL_Renderer* renderer, SDL_BlendMode blend, bool premultiplied_colours, std::string& why) {
    SDL_Texture* target = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_TARGET, 1, 1);
    SDL_Texture* tex = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, 1, 1);
    bool ok = target && tex;
    if (!ok) why = std::string("no textures: ") + SDL_GetError();
    if (ok && (SDL_SetTextureBlendMode(tex, blend) != 0 || SDL_SetRenderDrawBlendMode(renderer, blend) != 0)) {
        ok = false;
        why = std::string("blend mode refused: ") + SDL_GetError();
    }
    if (ok) {
        const uint8_t c = premultiplied_colours ? 0x40 : 0x80;
        const uint32_t px = 0x80000000u | (uint32_t)c << 16 | (uint32_t)c << 8 | c;
        SDL_UpdateTexture(tex, nullptr, &px, 4);
        SDL_SetRenderTarget(renderer, target);
        const SDL_Rect all{0, 0, 1, 1};
        for (int textured = 1; ok && textured >= 0; --textured) {
            SDL_SetRenderDrawColor(renderer, 255, 255, 255, 255);
            SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_NONE);
            SDL_RenderClear(renderer);
            SDL_SetRenderDrawBlendMode(renderer, blend);
            const SDL_Color col = textured ? SDL_Color{255, 255, 255, 255} : SDL_Color{c, c, c, 0x80};
            const SDL_Vertex v[3] = {{{-1, -1}, col, {0, 0}}, {{4, -1}, col, {1, 0}}, {{-1, 4}, col, {0, 1}}};
            uint32_t out = 0;
            if (SDL_RenderGeometry(renderer, textured ? tex : nullptr, v, 3, nullptr, 0) != 0) {
                ok = false;
                why = std::string("SDL_RenderGeometry failed: ") + SDL_GetError();
            } else if (SDL_RenderReadPixels(renderer, &all, SDL_PIXELFORMAT_ARGB8888, &out, 4) != 0) {
                ok = false;
                why = std::string("the target cannot be read back: ") + SDL_GetError();
            } else {
                const int got = (int)((out >> 8) & 255);
                if (got < 0xBF - 3 || got > 0xBF + 3) {
                    ok = false;
                    char text[96];
                    snprintf(text, sizeof text, "%s geometry blends to 0x%02x, not 0xbf",
                             textured ? "textured" : "plain", got);
                    why = text;
                }
            }
        }
        SDL_SetRenderTarget(renderer, nullptr);
    }
    SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_NONE);
    if (tex) SDL_DestroyTexture(tex);
    if (target) SDL_DestroyTexture(target);
    return ok;
}

bool big_quad_drawn(SDL_Renderer* renderer) {
    const int tw = 960, th = 540, w = 1920, h = 1080;
    SDL_Texture* target = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_TARGET, w, h);
    SDL_Texture* tex = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, tw, th);
    bool drawn = true;
    if (target && tex) {
        std::vector<uint32_t> px((size_t)tw * th, 0xFF336699u);
        SDL_UpdateTexture(tex, nullptr, px.data(), tw * 4);
        SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_NONE);
        SDL_SetRenderTarget(renderer, target);
        SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_NONE);
        SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
        SDL_RenderClear(renderer);
        const SDL_Color c{255, 255, 255, 255};
        const SDL_Vertex v[4] = {{{0, 0}, c, {0, 0}}, {{(float)w, 0}, c, {1, 0}},
                                 {{(float)w, (float)h}, c, {1, 1}}, {{0, (float)h}, c, {0, 1}}};
        const int idx[6] = {0, 1, 2, 0, 2, 3};
        uint32_t out = 0;
        const SDL_Rect middle{w / 2, h / 2, 1, 1};
        if (SDL_RenderGeometry(renderer, tex, v, 4, idx, 6) == 0 &&
            SDL_RenderReadPixels(renderer, &middle, SDL_PIXELFORMAT_ARGB8888, &out, 4) == 0)
            drawn = (out & 0xFFFFFF) == 0x336699;
        SDL_SetRenderTarget(renderer, nullptr);
    }
    if (tex) SDL_DestroyTexture(tex);
    if (target) SDL_DestroyTexture(target);
    return drawn;
}

}

bool supported(SDL_Renderer* renderer, std::string& why) {
    SDL_version v;
    SDL_GetVersion(&v);
    if (SDL_VERSIONNUM(v.major, v.minor, v.patch) < SDL_VERSIONNUM(2, 0, 18)) {
        why = "SDL " + std::to_string(v.major) + "." + std::to_string(v.minor) + "." + std::to_string(v.patch) +
              " is older than 2.0.18 (no SDL_RenderGeometry)";
        return false;
    }
    if (!renderer) {
        why = "no renderer";
        return false;
    }
    if (!SDL_RenderTargetSupported(renderer)) {
        why = "the renderer has no target textures";
        return false;
    }
    if (probe(renderer, premultiplied(), true, why)) {
        g_straight = false;
    } else {
        const std::string premultiplied_problem = why;
        if (!probe(renderer, SDL_BLENDMODE_BLEND, false, why)) {
            why = premultiplied_problem + "; straight alpha: " + why;
            return false;
        }
        g_straight = true;
        LOG("sdl gpu: %s; drawing with straight alpha instead", premultiplied_problem.c_str());
    }
    g_tile = !big_quad_drawn(renderer);
    if (g_tile)
        LOG("sdl gpu: the renderer leaves out big textured triangles; drawing pictures in %d-pixel tiles", kTile);
    return true;
}

gfx::GpuLink* start(SDL_Renderer* renderer) {
    if (g_link) return g_link;
    g_renderer = renderer;
    g_blend = g_straight ? SDL_BLENDMODE_BLEND : premultiplied();
    uint64_t budget = kTextureBudget;
    if (const char* e = getenv("PKGM_GPU_BUDGET_MB"))
        if (atoi(e) > 0) budget = (uint64_t)atoi(e) << 20;
    g_staging_memory.assign(kStagingBytes, 0);
    g_staging.init(g_staging_memory.data(), kStagingBytes);
    g_pool = new gfx::TexturePool(&g_textures, &g_staging, budget);
    g_pool->set_on_evict([] { lib::request_redraw(); });
    gfx::set_texture_pool(g_pool);
    g_link = new gfx::GpuLink(&g_staging, g_pool, &g_exchange);
    gfx::platform_clock_us = [] { return now_us(); };
    LOG("sdl gpu: ready: staging %u MB, texture budget %llu MB, uploads up to %llu MB a frame, %s alpha",
        (unsigned)(kStagingBytes >> 20), (unsigned long long)(budget >> 20), (unsigned long long)(kUploadBudget >> 20),
        g_straight ? "straight" : "premultiplied");
    return g_link;
}

void render(SDL_Texture* target) {
    if (!g_link || !target) return;
    int index = -1;
    bool fresh = false;
    if (const gfx::DrawList* list = g_exchange.take(&index, &fresh)) {
        if (fresh) ++g_lists;
        g_list = list;
    }
    const uint32_t frame = ++g_frame;
    upload(frame);
    draw(target, frame);
    report();
}

bool catch_up(SDL_Texture* target) {
    if (!g_link || !target || !g_list) return false;
    if (!g_left_out && g_pool->stats().pending == 0) return false;
    const uint32_t frame = ++g_frame;
    if (upload(frame) == 0) return false;
    draw(target, frame);
    report();
    return true;
}

void render_again(SDL_Texture* target) {
    if (!g_link || !target) return;
    const uint32_t frame = ++g_frame;
    upload(frame);
    draw(target, frame);
}

void device_reset() {
    if (!g_pool) return;
    size_t n = 0;
    for (auto& [offset, entry] : g_textures.entries) {
        (void)offset;
        if (entry.texture) SDL_DestroyTexture(entry.texture);
        entry.texture = nullptr;
        if (entry.id) g_pool->release(entry.id);
        entry.id = gfx::kNoTexture;
        ++n;
    }
    LOG("sdl gpu: the renderer was reset: %u textures to upload again", (unsigned)n);
    lib::request_redraw();
}

bool read_target(SDL_Texture* target, int w, int h, uint32_t* out) {
    if (!g_renderer || !target) return false;
    SDL_SetRenderTarget(g_renderer, target);
    const SDL_Rect all{0, 0, w, h};
    const bool ok = SDL_RenderReadPixels(g_renderer, &all, SDL_PIXELFORMAT_ARGB8888, out, w * 4) == 0;
    SDL_SetRenderTarget(g_renderer, nullptr);
    return ok;
}

}
