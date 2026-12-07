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
    CHECK(std::strcmp(ui::palette_label(ThemeId::Ps3, 0), "Blue") == 0);
    CHECK(std::strcmp(ui::palette_label(ThemeId::Ps3, 99), "Blue") == 0);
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
