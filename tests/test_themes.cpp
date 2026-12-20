#include <cstring>
#include <string>

#include "test.h"
#include "ui/theme.h"

using ui::ThemeId;

TEST(theme_names_round_trip) {
    const ThemeId all[] = {ThemeId::Obsidian, ThemeId::Ember, ThemeId::Tide, ThemeId::Ps1,
                           ThemeId::Ps2,      ThemeId::Ps3,   ThemeId::Psp};
    for (ThemeId id : all) CHECK(ui::theme_from_name(ui::theme_name(id)) == id);
    CHECK(std::strcmp(ui::theme_name(ThemeId::Obsidian), "obsidian") == 0);
    CHECK(std::strcmp(ui::theme_name(ThemeId::Ps3), "ps3") == 0);
    CHECK(std::strcmp(ui::theme_label(ThemeId::Ps3), "Wave") == 0);
}

TEST(theme_unknown_name_is_wave) {
    CHECK(ui::theme_from_name("") == ThemeId::Ps3);
    CHECK(ui::theme_from_name("modern") == ThemeId::Ps3);
    CHECK(ui::theme_from_name("arcade") == ThemeId::Ps3);
    CHECK(ui::theme_from_name("purple") == ThemeId::Ps3);
    CHECK(ui::theme_from_name("Obsidian") == ThemeId::Ps3);
}

TEST(theme_wave_starts_blue) {
    CHECK(std::strcmp(ui::palette_label(ThemeId::Ps3, 0), "Deep silver") == 0);
    CHECK(std::strcmp(ui::palette_label(ThemeId::Ps3, 99), "Deep silver") == 0);
}

TEST(theme_cycle_visits_all_seven) {
    ThemeId id = ThemeId::Obsidian;
    int seen = 0;
    for (int i = 0; i < 7; ++i) {
        seen |= 1 << (int)id;
        id = ui::next_theme(id, 1);
    }
    CHECK(id == ThemeId::Obsidian);
    CHECK(seen == 0x7F);
    for (int i = 0; i < 7; ++i) {
        const ThemeId next = ui::next_theme(id, 1);
        CHECK(ui::next_theme(next, -1) == id);
        id = next;
    }
}

TEST(theme_styles) {
    const ThemeId saved = ui::theme_id();
    const ThemeId fresh[] = {ThemeId::Obsidian, ThemeId::Ember, ThemeId::Tide, ThemeId::Ps1,
                             ThemeId::Ps2,      ThemeId::Ps3,   ThemeId::Psp};
    for (ThemeId id : fresh) {
        ui::set_theme(id);
        for (int pal = 0; pal < ui::palette_count(id); ++pal) {
            ui::set_palette(pal);
            for (int cols = ui::kMinColumns; cols <= ui::kMaxColumns; ++cols) {
                ui::set_grid_columns(cols);
                const ui::Style& st = ui::style();
                CHECK(!st.classic && st.layout == ui::StoreLayout::Grid && st.cols == cols);
                CHECK(st.box_w + (st.cols - 1) * st.col_pitch <= 1920 - 2 * 96);
                const int grows = (int)(st.box_w * st.focus_zoom / 2) + st.ring + st.ring_gap;
                CHECK(grows < st.col_pitch - st.box_w);
                CHECK(st.cta != st.cta_text);
            }
            CHECK(ui::theme().text != ui::theme().bg);
        }
        ui::set_palette(0);
    }
    ui::set_grid_columns(ui::kDefaultColumns);
    ui::set_theme(ThemeId::Obsidian);
    CHECK(ui::style().cols == 5 && ui::style().box_w == 304 && ui::style().col_pitch == 356);
    CHECK(!ui::style().cases);
    CHECK(std::strcmp(ui::palette_label(ThemeId::Ps3, 2), "Gold") == 0);
    ui::set_theme(saved);
}

TEST(custom_colours_add_one_palette_to_every_theme) {
    using namespace ui;
    const ThemeId before = theme_id();
    const int before_palette = palette_index();
    const int wave = palette_count(ThemeId::Ps3);
    std::vector<std::string> problems;
    CHECK(load_custom_colours(R"({"name": "Night", "bg": "#010203", "accent": "A0B0C0", "cta": "#112233",
                                  "glow": "#FFFFFF", "text": "white"})", problems) == 3);
    CHECK(problems.size() == 2);
    CHECK(custom_colours_loaded());
    CHECK(palette_count(ThemeId::Ps3) == wave + 1);
    CHECK(std::string(palette_label(ThemeId::Ps3, wave)) == "Night");
    CHECK(is_custom_palette(ThemeId::Ps3, wave));
    CHECK(!is_custom_palette(ThemeId::Ps3, 0));
    set_theme(ThemeId::Ps3);
    set_palette(0);
    const Theme base = theme();
    set_palette(wave);
    CHECK(theme().bg == gfx::rgb(0x010203));
    CHECK(theme().accent == gfx::rgb(0xA0B0C0));
    CHECK(theme().text == base.text);
    CHECK(style().cta == gfx::rgb(0x112233));
    problems.clear();
    CHECK(load_custom_colours(R"({"bg": "#FF0000"})", problems) == 1);
    CHECK(std::string(palette_label(ThemeId::Ps3, wave)) == "Custom");
    CHECK(theme().bg == gfx::rgb(0xFF0000));
    CHECK(style().cta == gfx::rgb(0xA9AFB7));
    CHECK(load_custom_colours("[1]", problems) == 0);
    CHECK(!custom_colours_loaded());
    CHECK(palette_count(ThemeId::Ps3) == wave);
    CHECK(theme().bg == base.bg);
    set_theme(before);
    set_palette(before_palette);
}
