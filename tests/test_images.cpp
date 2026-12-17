#include <stdlib.h>

#include "gfx/image.h"
#include "content/ps3/rules_ps3.h"
#include "store/catalog.h"
#include "test.h"
#include "ui/stub_glyphs.h"
#include "ui/tab_glyphs.h"

TEST(opaque_scaling_matches_the_general_path) {
    gfx::Image src;
    src.w = 420;
    src.h = 420;
    src.px.resize((size_t)src.w * src.h);
    srand(7);
    for (auto& p : src.px) p = 0xFF000000u | ((uint32_t)rand() & 0xFFFFFFu);
    gfx::Image general = src;
    src.opaque = true;
    general.opaque = false;
    for (const auto& size : {std::pair<int, int>{141, 196}, {230, 300}, {32, 18}, {600, 700}}) {
        const gfx::Image a = gfx::cover_image(src, size.first, size.second);
        const gfx::Image b = gfx::cover_image(general, size.first, size.second);
        CHECK(a.w == b.w && a.h == b.h && a.opaque);
        int worst = 0;
        for (size_t i = 0; i < a.px.size() && i < b.px.size(); ++i)
            for (int shift = 0; shift < 32; shift += 8) {
                const int d = abs((int)((a.px[i] >> shift) & 255) - (int)((b.px[i] >> shift) & 255));
                if (d > worst) worst = d;
            }
        CHECK(worst <= 1);
    }
}

TEST(smart_fit_fills_near_shapes_and_keeps_far_ones_whole) {
    auto make = [](int w, int h) {
        gfx::Image img;
        img.w = w;
        img.h = h;
        img.opaque = true;
        img.px.assign((size_t)w * h, 0xFF336699u);
        return img;
    };
    gfx::Image box = gfx::smart_image(make(300, 348), 200, 200);
    CHECK(box.w == 200 && box.h == 200);
    gfx::Image square = gfx::smart_image(make(240, 240), 200, 200);
    CHECK(square.w == 200 && square.h == 200);
    gfx::Image icon = gfx::smart_image(make(320, 176), 200, 200);
    CHECK(icon.w == 200 && icon.h == 110);
    gfx::Image ps2 = gfx::smart_image(make(200, 284), 200, 200);
    CHECK(ps2.h == 200 && ps2.w == 141);
}

TEST(jpeg_lays_transparency_over_the_matte) {
    gfx::Image icon;
    icon.w = icon.h = 16;
    icon.opaque = false;
    icon.px.assign((size_t)icon.w * icon.h, 0x00000000u);
    std::string jpeg;
    CHECK(gfx::encode_jpeg(icon, 90, jpeg, 0x14181E));
    gfx::Image back;
    CHECK(gfx::decode_image(jpeg, back));
    const uint32_t p = back.px[(size_t)8 * back.w + 8];
    CHECK(((p >> 16) & 255) < 40 && ((p >> 8) & 255) < 40 && (p & 255) < 50);
}

TEST(homebrew_stub_glyphs_decode_with_transparency) {
    for (const char* category : {"Utilities", "Media", "Emulators", "Games", "Other", "Unknown"}) {
        const gfx::Image* glyph = ui::homebrew_glyph(category);
        CHECK(glyph && glyph->w == 96 && glyph->h == 96 && !glyph->opaque);
        size_t lit = 0;
        for (uint32_t p : glyph->px) lit += (p >> 24) > 128;
        CHECK(lit > 300 && lit < 96 * 96 / 2);
    }
    CHECK(ui::homebrew_glyph("Games") != ui::homebrew_glyph("Media"));
}

TEST(every_tab_has_its_own_glyph_with_transparency) {
    std::vector<std::string> names{"store", "downloads", "settings"};
    for (store::Category c : content::ps3::tab_order()) names.push_back(store::category_key(c));
    for (const std::string& name : names) {
        gfx::Image glyph;
        CHECK(gfx::decode_image(ui::tab_glyph_png(name), glyph));
        CHECK(glyph.w == 96 && glyph.h == 96 && !glyph.opaque);
        size_t lit = 0;
        for (uint32_t p : glyph.px) lit += (p >> 24) > 128;
        CHECK(lit > 200 && lit < 96 * 96 / 2);
        if (name != "store") CHECK(ui::tab_glyph_png(name) != ui::tab_glyph_png("store"));
    }
    CHECK(ui::tab_glyph_png("unknown") == ui::tab_glyph_png("store"));
}
