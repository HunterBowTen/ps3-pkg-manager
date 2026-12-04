#include "gfx/cover_preview.h"

#include <stdio.h>

#include <algorithm>
#include <array>
#include <memory>
#include <unordered_map>
#include <vector>

#include "core/fs.h"
#include "core/worker.h"

namespace gfx {

namespace {

constexpr int kCells = kPreviewW * kPreviewH;
constexpr size_t kRecord = 8 + kCells * 2;
constexpr size_t kMaxPreviews = 20000;
constexpr size_t kWriteBatch = 16;
constexpr size_t kMaxEnlarged = 160;
constexpr int kEnlargedW = kPreviewW * 4, kEnlargedH = kPreviewH * 4;

using Tiny = std::array<uint16_t, kCells>;

struct Enlarged {
    Image image;
    uint64_t used = 0;
};

std::string g_path;
bool g_loaded = false;
bool g_writing = false;
uint64_t g_generation = 0;
std::unordered_map<uint64_t, Tiny> g_tiny;
std::string g_unwritten;
std::unordered_map<uint64_t, Enlarged> g_enlarged;
uint64_t g_clock = 0;

uint64_t key_of(const std::string& source) {
    uint64_t h = 1469598103934665603ull;
    for (unsigned char ch : source) h = (h ^ ch) * 1099511628211ull;
    return h ? h : 1;
}

uint16_t rgb565(uint32_t r, uint32_t g, uint32_t b) { return (uint16_t)((r >> 3) << 11 | (g >> 2) << 5 | (b >> 3)); }
void unpack(uint16_t c, int& r, int& g, int& b) {
    r = ((c >> 11) & 31) * 255 / 31;
    g = ((c >> 5) & 63) * 255 / 63;
    b = (c & 31) * 255 / 31;
}

void append_record(std::string& out, uint64_t key, const Tiny& t) {
    for (int i = 7; i >= 0; --i) out.push_back((char)(key >> (i * 8)));
    for (uint16_t c : t) {
        out.push_back((char)(c >> 8));
        out.push_back((char)c);
    }
}

void write_unwritten() {
    if (g_writing || g_path.empty() || g_unwritten.empty() || !g_loaded) return;
    g_writing = true;
    auto data = std::make_shared<std::string>(std::move(g_unwritten));
    g_unwritten.clear();
    const std::string path = g_path;
    const uint64_t generation = g_generation;
    lib::run_async(
        [path, data, generation]() {
            lib::make_dirs(lib::parent_dir(path));
            FILE* f = fopen(path.c_str(), "ab");
            if (f) {
                fwrite(data->data(), 1, data->size(), f);
                fclose(f);
            }
            lib::post([generation]() {
                if (generation != g_generation) return;
                g_writing = false;
                if (g_unwritten.size() >= kWriteBatch * kRecord) write_unwritten();
            });
        },
        0);
}

constexpr float kLift = 1.35f, kLiftFloor = 0.12f;
void enlarge(const Tiny& t, Image& out) {
    out = Image();
    out.w = kEnlargedW;
    out.h = kEnlargedH;
    out.px.resize((size_t)kEnlargedW * kEnlargedH);
    int r[kCells], g[kCells], b[kCells];
    for (int i = 0; i < kCells; ++i) unpack(t[i], r[i], g[i], b[i]);
    for (int y = 0; y < kEnlargedH; ++y) {
        const float fy = std::min(std::max((y + 0.5f) * kPreviewH / kEnlargedH - 0.5f, 0.f), (float)(kPreviewH - 1));
        const int y0 = (int)fy, y1 = std::min(y0 + 1, kPreviewH - 1);
        const float wy = fy - y0;
        for (int x = 0; x < kEnlargedW; ++x) {
            const float fx = std::min(std::max((x + 0.5f) * kPreviewW / kEnlargedW - 0.5f, 0.f), (float)(kPreviewW - 1));
            const int x0 = (int)fx, x1 = std::min(x0 + 1, kPreviewW - 1);
            const float wx = fx - x0;
            const int a = y0 * kPreviewW + x0, bq = y0 * kPreviewW + x1, cq = y1 * kPreviewW + x0, d = y1 * kPreviewW + x1;
            auto mix = [&](const int* v) {
                const float top = v[a] + (v[bq] - v[a]) * wx, bottom = v[cq] + (v[d] - v[cq]) * wx;
                const float c = top + (bottom - top) * wy;
                return (uint32_t)std::min(255.f, c * kLift + (255.f - c) * kLiftFloor + 0.5f);
            };
            out.px[(size_t)y * kEnlargedW + x] = 0xFF000000u | mix(r) << 16 | mix(g) << 8 | mix(b);
        }
    }
}

}

void preview_set_file(const std::string& path) {
    ++g_generation;
    g_path = path;
    g_loaded = path.empty();
    g_writing = false;
    g_unwritten.clear();
    if (path.empty()) return;
    const uint64_t generation = g_generation;
    lib::run_async(
        [path, generation]() {
            auto bytes = std::make_shared<std::string>();
            if (!lib::read_file(path, *bytes, (uint64_t)kMaxPreviews * kRecord * 2)) bytes->clear();
            lib::post([bytes, generation]() {
                if (generation != g_generation) return;
                const size_t n = bytes->size() / kRecord;
                for (size_t i = 0; i < n && g_tiny.size() < kMaxPreviews; ++i) {
                    const unsigned char* p = (const unsigned char*)bytes->data() + i * kRecord;
                    uint64_t key = 0;
                    for (int k = 0; k < 8; ++k) key = key << 8 | p[k];
                    Tiny t;
                    for (int c = 0; c < kCells; ++c) t[c] = (uint16_t)(p[8 + c * 2] << 8 | p[9 + c * 2]);
                    g_tiny.emplace(key, t);
                }
                g_loaded = true;
                write_unwritten();
            });
        },
        0);
}

void preview_note(const std::string& source, const Image& cover) {
    if (source.empty() || cover.w < kPreviewW || cover.h < kPreviewH || cover.px.empty()) return;
    const uint64_t key = key_of(source);
    if (g_tiny.count(key) || g_tiny.size() >= kMaxPreviews) return;
    Tiny t;
    for (int cy = 0; cy < kPreviewH; ++cy)
        for (int cx = 0; cx < kPreviewW; ++cx) {
            uint32_t sr = 0, sg = 0, sb = 0;
            for (int sy = 0; sy < 4; ++sy)
                for (int sx = 0; sx < 4; ++sx) {
                    const int x = (cx * 4 + sx) * cover.w / (kPreviewW * 4) + cover.w / (kPreviewW * 8);
                    const int y = (cy * 4 + sy) * cover.h / (kPreviewH * 4) + cover.h / (kPreviewH * 8);
                    const uint32_t p = cover.px[(size_t)std::min(y, cover.h - 1) * cover.w + std::min(x, cover.w - 1)];
                    const uint32_t a = p >> 24;
                    sr += ((p >> 16) & 255) * a / 255;
                    sg += ((p >> 8) & 255) * a / 255;
                    sb += (p & 255) * a / 255;
                }
            t[cy * kPreviewW + cx] = rgb565(sr / 16, sg / 16, sb / 16);
        }
    g_tiny.emplace(key, t);
    if (g_path.empty()) return;
    append_record(g_unwritten, key, t);
    if (g_unwritten.size() >= kWriteBatch * kRecord) write_unwritten();
}

const Image* preview_get(const std::string& source) {
    if (source.empty() || g_tiny.empty()) return nullptr;
    const uint64_t key = key_of(source);
    auto made = g_enlarged.find(key);
    if (made != g_enlarged.end()) {
        made->second.used = ++g_clock;
        return &made->second.image;
    }
    auto tiny = g_tiny.find(key);
    if (tiny == g_tiny.end()) return nullptr;
    if (g_enlarged.size() >= kMaxEnlarged) {
        auto oldest = g_enlarged.begin();
        for (auto it = g_enlarged.begin(); it != g_enlarged.end(); ++it)
            if (it->second.used < oldest->second.used) oldest = it;
        g_enlarged.erase(oldest);
    }
    Enlarged& e = g_enlarged[key];
    enlarge(tiny->second, e.image);
    e.used = ++g_clock;
    return &e.image;
}

void preview_reset() {
    ++g_generation;
    g_path.clear();
    g_loaded = false;
    g_writing = false;
    g_unwritten.clear();
    g_tiny.clear();
    g_enlarged.clear();
}

}
