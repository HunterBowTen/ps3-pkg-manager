#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <chrono>
#include <string>
#include <vector>

#include "gfx/canvas.h"
#include "gfx/draw_list.h"
#include "gfx/raster.h"
#include "gfx/font.h"
#include "gfx/image.h"
#include "test.h"

namespace {

using gfx::Canvas;
using gfx::Color;
using gfx::Face;
using gfx::Rect;

bool fonts_ready() {
    static const bool ok = gfx::fonts_init("third_party/fonts");
    return ok;
}

uint64_t fnv(const std::vector<uint32_t>& px) {
    uint64_t h = 1469598103934665603ull;
    for (uint32_t v : px)
        for (int i = 0; i < 4; ++i) {
            h ^= (v >> (i * 8)) & 255;
            h *= 1099511628211ull;
        }
    return h;
}

void write_ppm(const std::string& path, const std::vector<uint32_t>& px, int w, int h) {
    FILE* f = fopen(path.c_str(), "wb");
    if (!f) return;
    fprintf(f, "P6\n%d %d\n255\n", w, h);
    std::vector<uint8_t> row((size_t)w * 3);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const uint32_t v = px[(size_t)y * w + x];
            row[x * 3] = (v >> 16) & 255;
            row[x * 3 + 1] = (v >> 8) & 255;
            row[x * 3 + 2] = v & 255;
        }
        fwrite(row.data(), 1, row.size(), f);
    }
    fclose(f);
}

gfx::Image pattern(int w, int h, float density, bool opaque, uint32_t seed) {
    gfx::Image img;
    img.w = w;
    img.h = h;
    img.density = density;
    img.opaque = opaque;
    img.px.resize((size_t)w * h);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const uint32_t r = (x * 7 + seed) & 255, g = (y * 5 + seed * 3) & 255, b = ((x ^ y) * 3) & 255;
            const uint32_t a = opaque ? 255 : (uint32_t)((x + y) * 255 / (w + h));
            img.px[(size_t)y * w + x] = (a << 24) | (r << 16) | (g << 8) | b;
        }
    return img;
}

void scene_widgets(Canvas& c) {
    const float s = gfx::render_scale();
    c.clear(gfx::rgb(0x101820));
    c.fill_vgradient({0, 0, 1920, 1080}, gfx::rgb(0x203040), gfx::rgb(0x050505));
    c.fill({100, 100, 300, 200}, gfx::rgb(0xFF0000));
    c.fill({250, 150, 300, 200}, gfx::with_alpha(gfx::rgb(0x00FF00), 128));
    c.fill({-50, -50, 120, 120}, gfx::with_alpha(gfx::rgb(0xFFFFFF), 60));
    c.fill({1900, 1060, 100, 100}, gfx::rgb(0x00FFFF));
    c.fill({600, 100, 0, 50}, gfx::rgb(0xFFFFFF));
    c.fill({600, 100, 50, 50}, gfx::with_alpha(gfx::rgb(0xFFFFFF), 0));
    for (int i = 0; i < 6; ++i) {
        const int r = i * 9;
        c.fill_rounded({600 + i * 110, 100, 100, 70}, r, gfx::with_alpha(gfx::rgb(0x3366FF), 120 + i * 20));
        c.stroke_rounded({600 + i * 110, 200, 100, 70}, r, 1 + i, gfx::rgb(0xFFCC00));
    }
    c.fill_rounded({1300, 100, 40, 200}, 100, gfx::rgb(0x99FF99));
    c.stroke_rounded({1360, 100, 80, 80}, 6, 20, gfx::with_alpha(gfx::rgb(0xFF00FF), 200));
    c.fill_rounded_except({1500, 80, 300, 250}, 24, gfx::with_alpha(gfx::rgb(0x000000), 90), {1530, 110, 240, 190});
    c.fill_rounded_except({1500, 380, 300, 100}, 24, gfx::with_alpha(gfx::rgb(0x000000), 90), {0, 0, 10, 10});
    c.fill_circle(200, 500, 60, gfx::rgb(0xFFFFFF));
    c.fill_circle(360, 500, 3, gfx::with_alpha(gfx::rgb(0xFF8800), 180));
    c.stroke_circle(520, 500, 60, 6, gfx::rgb(0x88FF88));
    c.stroke_circle(680, 500, 40, 2, gfx::with_alpha(gfx::rgb(0x8888FF), 150));
    c.line(800, 420, 1000, 580, 3, gfx::rgb(0xFFFFFF));
    c.line(800, 580, 1000, 420, 1.5f, gfx::with_alpha(gfx::rgb(0xFF0000), 200));
    c.line(1020, 500, 1020, 500, 8, gfx::rgb(0x00FF00));

    c.push_clip({100, 650, 600, 300});
    c.fill({0, 600, 1920, 400}, gfx::with_alpha(gfx::rgb(0x223344), 200));
    c.push_clip({400, 700, 600, 100});
    c.fill_rounded({300, 680, 500, 200}, 30, gfx::rgb(0xAA5500));
    gfx::draw_text(c, Face::SansBold, 40, 380, 690, "Clipped twice", gfx::rgb(0xFFFFFF));
    c.pop_clip();
    c.push_clip({3000, 3000, 100, 100});
    c.fill({0, 0, 1920, 1080}, gfx::rgb(0xFF0000));
    c.pop_clip();
    c.push_clip({200, 700, 0, 0});
    c.fill_circle(200, 700, 50, gfx::rgb(0xFF0000));
    c.pop_clip();
    c.stroke_circle(150, 900, 80, 10, gfx::rgb(0xFFFFFF));
    c.pop_clip();
    c.pop_clip();

    static const gfx::Image native = pattern((int)(200 * s + 0.5f), (int)(150 * s + 0.5f), s, true, 1);
    static const gfx::Image alpha = pattern((int)(200 * s + 0.5f), (int)(150 * s + 0.5f), s, false, 2);
    static const gfx::Image other = pattern(150, 100, 1.5f, true, 3);
    c.draw_image(native, 800, 650);
    c.draw_image(alpha, 820, 670);
    c.draw_image(native, 1050, 650, 128);
    c.draw_image(other, 1300, 650);
    c.draw_image(alpha, 1300, 800, 200);
    c.draw_image_rounded(native, 1500, 650, 20);
    c.draw_image_rounded(alpha, 1500, 830, 40);
    c.draw_image_rounded(other, 1720, 650, 16);
    c.push_clip({1720, 700, 100, 60});
    c.draw_image(other, 1700, 680);
    c.draw_image_rounded(native, 1700, 700, 30);
    c.pop_clip();
    c.draw_image(native, 1850, 1000);

    {
        uint32_t* px = c.pixels();
        const int pw = c.pixel_width();
        for (int y = c.px(960); y < c.px(1000); ++y)
            for (int x = c.px(40); x < c.px(240); ++x) px[(size_t)y * pw + x] = 0xFF00FF00u ^ (uint32_t)(x * y);
    }
    c.fill({100, 970, 100, 20}, gfx::with_alpha(gfx::rgb(0x000000), 150));

    gfx::draw_text(c, Face::Sans, 24, 300, 960, "The quick brown fox jumps over the lazy dog", gfx::rgb(0xFFFFFF));
    gfx::draw_text(c, Face::SansSemiBold, 32, 300, 1000, "Store  Library  Downloads  Settings",
                   gfx::with_alpha(gfx::rgb(0xFFFFFF), 160));
    gfx::draw_text_baseline(c, Face::SansBold, 28, 1100, 1040, "Bold baseline \xC3\xA9\xC3\xA0", gfx::rgb(0xFFEEAA));
    gfx::draw_text(c, Face::SansSemiBold, 20, 1100, 930, "0123456789ABCDEF", gfx::rgb(0x88FF88));
    gfx::draw_text(c, Face::Sans, 26, 1500, 990, "\xE3\x82\xB2\xE3\x83\xBC\xE3\x83\xA0 \xD0\x98\xD0\xB3\xD1\x80\xD0\xB0",
                   gfx::rgb(0xFFFFFF));
    gfx::draw_wrapped(c, Face::Sans, 22, 40, 380, 520,
                      "A long paragraph that wraps onto several lines, with an ellipsis at the end when it runs out "
                      "of room for all the words that were given to it.",
                      gfx::rgb(0xDDDDDD), 2);
    gfx::draw_text(c, Face::SansBold, 60, 1700, 20, "Off the edge", gfx::rgb(0xFFFFFF));
}

void scene_store(Canvas& c) {
    const float s = gfx::render_scale();
    static std::vector<gfx::Image> covers;
    if (covers.empty() || covers[0].density != s) {
        covers.clear();
        for (int i = 0; i < 6; ++i) covers.push_back(pattern((int)(220 * s + 0.5f), (int)(260 * s + 0.5f), s, true, i * 40));
    }
    c.fill_vgradient({0, 0, 1920, 1080}, gfx::rgb(0x1A2233), gfx::rgb(0x080A10));
    c.fill({0, 0, 1920, 110}, gfx::with_alpha(gfx::rgb(0x000000), 120));
    for (int i = 0; i < 5; ++i)
        gfx::draw_text(c, Face::SansSemiBold, 30, 80 + i * 220, 36, i == 1 ? "Games" : "Tab", gfx::rgb(0xFFFFFF));
    c.push_clip({0, 110, 1920, 860});
    for (int row = 0; row < 3; ++row)
        for (int col = 0; col < 7; ++col) {
            const Rect r{60 + col * 260, 140 + row * 330 - 40, 220, 260};
            const bool focus = row == 1 && col == 2;
            c.fill_rounded({r.x - 6, r.y - 6, r.w + 12, r.h + 12}, 20, gfx::with_alpha(gfx::rgb(0x000000), 60));
            c.draw_image_rounded(covers[(row * 7 + col) % covers.size()], r.x, r.y, 14);
            if (focus) c.stroke_rounded({r.x - 4, r.y - 4, r.w + 8, r.h + 8}, 18, 4, gfx::rgb(0xFFFFFF));
            const std::string name = gfx::ellipsize(Face::Sans, 22, "Synthetic Game number " + std::to_string(row * 7 + col), r.w);
            gfx::draw_text(c, Face::Sans, 22, r.x, r.bottom() + 8, name, gfx::with_alpha(gfx::rgb(0xFFFFFF), 220));
        }
    c.pop_clip();
    c.fill({0, 980, 1920, 100}, gfx::with_alpha(gfx::rgb(0x000000), 140));
    c.fill_circle(100, 1030, 18, gfx::rgb(0x3399FF));
    gfx::draw_text(c, Face::Sans, 24, 130, 1016, "Open    Options    Back", gfx::rgb(0xFFFFFF));
}

using Scene = void (*)(Canvas&);

struct Golden {
    const char* name;
    Scene scene;
    bool arcade;
    int pw, ph;
    uint64_t hash;
};

Golden g_goldens[] = {
    {"widgets", scene_widgets, false, 1280, 720, 0x712a6b1e27314822ull},
    {"widgets", scene_widgets, false, 1920, 1080, 0x0ab5bb185f2baf3aull},
    {"widgets-arcade", scene_widgets, true, 1280, 720, 0x4a3e185c31a021a0ull},
    {"widgets-arcade", scene_widgets, true, 1920, 1080, 0x74e8fcd00e0fe3e5ull},
    {"store", scene_store, false, 1280, 720, 0xaf867c6f50af3455ull},
    {"store", scene_store, false, 1920, 1080, 0xc64ad27d6c0dad6dull},
};

enum class Mode { Immediate, Deferred };

std::vector<uint32_t> render(const Golden& g, Mode mode) {
    gfx::set_render_scale((float)g.ph / 1080);
    gfx::set_square_corners(g.arcade);
    gfx::set_pixel_text(g.arcade);
    std::vector<uint32_t> px((size_t)g.pw * g.ph, 0xFF000000u);
    if (mode == Mode::Immediate) {
        Canvas c(px.data(), g.pw, g.ph, 1920, 1080);
        g.scene(c);
    } else {
        static gfx::DrawList list;
        static gfx::SoftwareBackend backend;
        backend.set_target(px.data(), g.pw, g.ph);
        {
            Canvas c(list, &backend, g.pw, g.ph, 1920, 1080);
            g.scene(c);
            c.flush();
        }
        backend.set_target(nullptr, 0, 0);
    }
    gfx::set_square_corners(false);
    gfx::set_pixel_text(false);
    gfx::set_render_scale(1.f);
    return px;
}

void check_golden(Mode mode) {
    CHECK(fonts_ready());
    const char* dump = getenv("PKGM_GOLDEN_DUMP");
    for (const Golden& g : g_goldens) {
        const std::vector<uint32_t> px = render(g, mode);
        const uint64_t h = fnv(px);
        char file[160];
        snprintf(file, sizeof file, "%s-%dx%d%s.ppm", g.name, g.pw, g.ph, mode == Mode::Deferred ? "-deferred" : "");
        if (dump) write_ppm(std::string(dump) + "/" + file, px, g.pw, g.ph);
        if (h != g.hash) {
            const char* tmp = getenv("TMPDIR");
            const std::string path = std::string(tmp && *tmp ? tmp : "/tmp") + "/" + file;
            write_ppm(path, px, g.pw, g.ph);
            printf("    golden %s %dx%d: 0x%016llxull, expected 0x%016llxull (frame in %s)\n", g.name, g.pw, g.ph,
                   (unsigned long long)h, (unsigned long long)g.hash, path.c_str());
        }
        CHECK(h == g.hash);
    }
}

}

TEST(draw_golden_immediate) { check_golden(Mode::Immediate); }
TEST(draw_golden_deferred) { check_golden(Mode::Deferred); }

TEST(draw_deferred_matches_immediate) {
    CHECK(fonts_ready());
    for (const Golden& g : g_goldens) {
        const std::vector<uint32_t> a = render(g, Mode::Immediate), b = render(g, Mode::Deferred);
        size_t differ = 0;
        for (size_t i = 0; i < a.size(); ++i) differ += a[i] != b[i];
        if (differ) printf("    %s %dx%d: %zu pixels differ\n", g.name, g.pw, g.ph, differ);
        CHECK(differ == 0);
    }
}

TEST(draw_bench) {
    if (!getenv("PKGM_DRAW_BENCH")) return;
    CHECK(fonts_ready());
    for (const Golden& g : g_goldens) {
        if (strcmp(g.name, "store") != 0 && strcmp(g.name, "widgets") != 0) continue;
        for (Mode mode : {Mode::Immediate, Mode::Deferred}) {
            render(g, mode);
            const int n = 60;
            const auto t0 = std::chrono::steady_clock::now();
            for (int i = 0; i < n; ++i) render(g, mode);
            const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() / n;
            printf("    bench %s %dx%d %s: %.3f ms a frame\n", g.name, g.pw, g.ph,
                   mode == Mode::Immediate ? "immediate" : "deferred", ms);
        }
    }
}
