#include "store/covers.h"
#include "store/open_media.h"
#include "test.h"

TEST(icon_cover_keeps_transparent_ground_dark) {
    gfx::Image icon;
    icon.w = 320;
    icon.h = 176;
    icon.opaque = false;
    icon.px.assign((size_t)icon.w * icon.h, 0x00FFFFFFu);
    for (int y = 80; y < 96; ++y)
        for (int x = 40; x < 280; x += 3) icon.px[(size_t)y * icon.w + x] = 0xFFFFFFFFu;
    const gfx::Image out = store::icon_on_ground(icon, 512);
    CHECK(out.w == 320 && out.h == 320 && out.opaque);
    int brightest = 0;
    for (int y = 0; y < out.h; ++y)
        for (int x = 0; x < out.w; ++x) {
            if (y >= 152 && y < 168) continue;
            const uint32_t p = out.px[(size_t)y * out.w + x];
            const int lum = (int)(((p >> 16) & 255) + ((p >> 8) & 255) + (p & 255)) / 3;
            if (lum > brightest) brightest = lum;
        }
    CHECK(brightest < 50);
    CHECK((out.px[(size_t)(72 + 88) * 320 + 40] & 0xFFFFFF) == 0xFFFFFF);
}

TEST(mini_icon_sits_on_its_own_background) {
    gfx::Image icon;
    icon.w = 144;
    icon.h = 80;
    icon.opaque = true;
    icon.px.assign((size_t)144 * 80, 0xFF2040C0u);
    gfx::Image art;
    art.w = 480;
    art.h = 272;
    art.opaque = true;
    art.px.resize((size_t)480 * 272);
    for (int y = 0; y < 272; ++y)
        for (int x = 0; x < 480; ++x) art.px[(size_t)y * 480 + x] = (x / 16 + y / 16) % 2 ? 0xFFF0C020u : 0xFF20A040u;
    const gfx::Image out = store::icon_on_art(icon, art, 512);
    CHECK(out.w == 320 && out.h == 320 && out.opaque);
    CHECK(out.px[(size_t)(80 + 80) * 320 + 160] == 0xFF2040C0u);
    CHECK(out.px[(size_t)82 * 320 + 18] == 0xFF2040C0u && out.px[(size_t)237 * 320 + 301] == 0xFF2040C0u);
    CHECK(out.px[(size_t)160 * 320 + 4] != 0xFF2040C0u);
    bool yellow = false, green = false;
    for (int x = 0; x < 320; ++x) {
        const uint32_t p = out.px[(size_t)2 * 320 + x];
        yellow = yellow || p == 0xFFF0C020u;
        green = green || p == 0xFF20A040u;
    }
    CHECK(yellow && green);
    const gfx::Image plain = store::icon_on_art(icon, gfx::Image(), 512);
    CHECK(plain.w == 144 && plain.h == 144);
}

TEST(mini_icon_shadow_follows_its_badge_not_its_box) {
    gfx::Image icon;
    icon.w = 144;
    icon.h = 80;
    icon.opaque = false;
    icon.px.assign((size_t)144 * 80, 0x00000000u);
    for (int y = 0; y < 80; ++y)
        for (int x = 32; x < 112; ++x) icon.px[(size_t)y * 144 + x] = 0xFF2040C0u;
    gfx::Image art;
    art.w = 480;
    art.h = 272;
    art.opaque = true;
    art.px.assign((size_t)480 * 272, 0xFFC0C0C0u);
    const gfx::Image out = store::icon_on_art(icon, art, 512);
    CHECK(out.w == 320 && out.h == 320);
    CHECK(out.px[(size_t)160 * 320 + 160] == 0xFF2040C0u);
    CHECK(out.px[(size_t)160 * 320 + 4] == 0xFFC0C0C0u);
    CHECK(out.px[(size_t)160 * 320 + 40] == 0xFFC0C0C0u);
    CHECK(out.px[(size_t)160 * 320 + 315] == 0xFFC0C0C0u);
    CHECK((out.px[(size_t)160 * 320 + 76] & 0xFF) < 0xC0);
}

TEST(boxart_names_match_loosely_but_not_sequels) {
    auto match = [](store::Category c, const std::string& name, const std::string& region,
                    const std::vector<std::string>& names) {
        store::Item item;
        item.category = c;
        item.name = name;
        item.region = region;
        return store::libretro_match(item, names);
    };
    using store::Category;
    using V = std::vector<std::string>;
    CHECK(match(Category::PS2, "Final Fantasy X", "US", V{"Final Fantasy 10 (USA)", "Final Fantasy 12 (USA)"}) ==
          "Final Fantasy 10 (USA)");
    CHECK(match(Category::PS1, "Tamagogumi", "JP", V{"Tamago Gumi (Japan)"}) == "Tamago Gumi (Japan)");
    CHECK(match(Category::PS2, "Midnight Club", "US", V{"Midnight Club - Street Racing (USA)"}) ==
          "Midnight Club - Street Racing (USA)");
    CHECK(match(Category::PS1, "Tamago-gumi", "JP", V{"Tamago Gumi 2 (Japan)"}).empty());
    CHECK(match(Category::PS2, "Ape Escape - English Version", "EU", V{"Ape Escape (Europe)"}) == "Ape Escape (Europe)");
    CHECK(match(Category::PSP, "HYSTERIA PROJECT 2", "US", V{"Hysteria Project (Europe)"}).empty());
    CHECK(match(Category::PSP, "MLB 11 The Show PSP", "US", V{"MLB 11 - The Show (USA)"}) == "MLB 11 - The Show (USA)");
    CHECK(match(Category::PS2, "Star Wars", "US", V{"Star Wars - Bounty Hunter (USA)", "Star Wars - Starfighter (USA)"}).empty());
}

TEST(psn_titles_find_their_disc_twins) {
    const std::string titles =
        "TITLES = https://www.gametdb.com (type: PS3 language: EN)\n"
        "BLES01275 = Battlefield 3\nBLUS30762 = Battlefield 3\nNPUB30742 = Battlefield 3\n"
        "BCUS98177 = Sports Champions\nBCES00795 = Sports Champions\nBCUS98164 = Sports Champions 2\n"
        "BLUS30852 = Plants vs. Zombies\n";
    auto twins = [&](const std::string& id, const std::string& name) {
        store::Item item;
        item.category = store::Category::Games;
        item.title_id = id;
        item.name = name;
        return store::gametdb_disc_twins_in(titles, item, 3);
    };
    using V = std::vector<std::string>;
    CHECK(twins("NPUB30742", "Battlefield 3™ (US)") == V({"BLUS30762", "BLES01275"}));
    CHECK(twins("NPEA00370", "Sports Champions (EU)") == V({"BCES00795", "BCUS98177"}));
    CHECK(twins("NPUA80670", "Sports Champions (US)") == V({"BCUS98177", "BCES00795"}));
    CHECK(twins("NPUB99999", "Plants VS Zombies (US)") == V({"BLUS30852"}));
    CHECK(twins("NPUB99998", "Sports Champions 3 (US)").empty());
    CHECK(twins("BLUS30762", "Battlefield 3 (US)").empty());
}

TEST(ps2_icon_gives_its_case) {
    gfx::Image icon;
    icon.w = 320;
    icon.h = 176;
    icon.opaque = true;
    icon.px.assign((size_t)320 * 176, 0xFF000000u);
    for (int y = 14; y < 162; ++y)
        for (int x = 106; x < 214; ++x) icon.px[(size_t)y * 320 + x] = 0xFF101830u;
    for (int y = 18; y < 158; ++y)
        for (int x = 110; x < 210; ++x) icon.px[(size_t)y * 320 + x] = 0xFFC08040u;
    const gfx::Image c = store::ps2_case_from_icon(icon);
    CHECK(c.w == 98 && c.h == 138 && c.opaque);
    bool dark_edge = false;
    for (int x = 0; x < c.w; ++x)
        dark_edge = dark_edge || c.px[(size_t)x] != 0xFFC08040u || c.px[(size_t)(c.h - 1) * c.w + x] != 0xFFC08040u;
    for (int y = 0; y < c.h; ++y)
        dark_edge = dark_edge || c.px[(size_t)y * c.w] != 0xFFC08040u || c.px[(size_t)y * c.w + c.w - 1] != 0xFFC08040u;
    CHECK(!dark_edge);
    const gfx::Image kept = store::icon_on_ground(icon, 320);
    const gfx::Image again = store::ps2_case_from_icon(kept);
    CHECK(!again.empty() && again.h > again.w && again.h >= 136);
    gfx::Image small;
    small.w = 320;
    small.h = 176;
    small.opaque = true;
    small.px.assign((size_t)320 * 176, 0xFF000000u);
    for (int y = 40; y < 140; ++y)
        for (int x = 125; x < 195; ++x) small.px[(size_t)y * 320 + x] = 0xFFC08040u;
    CHECK(store::ps2_case_from_icon(small).empty());
    gfx::Image wide = icon;
    for (int y = 40; y < 140; ++y)
        for (int x = 20; x < 300; ++x) wide.px[(size_t)y * 320 + x] = 0xFFFFFFFFu;
    CHECK(store::ps2_case_from_icon(wide).empty());
    gfx::Image square;
    square.w = 320;
    square.h = 176;
    square.opaque = true;
    square.px.assign((size_t)320 * 176, 0xFF000000u);
    for (int y = 28; y < 148; ++y)
        for (int x = 100; x < 220; ++x) square.px[(size_t)y * 320 + x] = 0xFFFFFFFFu;
    CHECK(store::ps2_case_from_icon(square).empty());
    CHECK(store::ps2_case_from_icon(gfx::Image()).empty());
}

TEST(region_twin_lends_the_us_cover_to_the_same_game_in_another_region) {
    std::vector<store::Item> lists[(int)store::Category::Count];
    auto add = [&](store::Category c, const std::string& name, const std::string& content_id) {
        store::Item it;
        it.category = c;
        it.name = name;
        it.content_id = content_id;
        it.title_id = content_id.substr(7, 9);
        lists[(int)c].push_back(it);
    };
    add(store::Category::Games, "Shakedown: Hawaii", "UP2077-NPUB31877_00-SHAKEDOWNHAWAII0");
    add(store::Category::Games, "Shakedown: Hawaii", "EP2077-NPEB02471_00-GSHAKEDOWN000001");
    add(store::Category::Demos, "Rainbow Skies", "UP1234-NPUB99999_00-RAINBOWSKIESDEMO");
    store::index_region_twins(lists, (size_t)store::Category::Count);
    CHECK(store::region_twin(store::Category::Games, "Shakedown Hawaii (EU)") == "UP2077-NPUB31877_00-SHAKEDOWNHAWAII0");
    CHECK(store::region_twin(store::Category::Games, "Rainbow Skies").empty());
    CHECK(store::region_twin(store::Category::Demos, "Rainbow Skies™") == "UP1234-NPUB99999_00-RAINBOWSKIESDEMO");
    CHECK(store::region_twin(store::Category::Games, "Unknown Game").empty());
    store::index_region_twins(lists, 0);
    CHECK(store::region_twin(store::Category::Games, "Shakedown: Hawaii").empty());
}
