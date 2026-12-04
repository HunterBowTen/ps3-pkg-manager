#pragma once
#include <stdint.h>
#include <string>

#include "gfx/canvas.h"

namespace ui {

struct Theme {
    gfx::Color bg, bg_top, surface, surface_hi, text, muted, faint, accent, accent_text, divider, focus, error, success,
        warning;
};

enum class ThemeId { Modern, Arcade, Obsidian, Ember, Tide, Ps1, Ps2, Ps3, Psp };
void set_theme(ThemeId id);
ThemeId theme_id();
inline bool arcade() { return theme_id() == ThemeId::Arcade; }
bool blink_on(uint64_t now_ms);

ThemeId theme_from_name(const std::string& name);
const char* theme_name(ThemeId id);
const char* theme_label(ThemeId id);
ThemeId next_theme(ThemeId id, int step);

const Theme& theme();

int palette_count(ThemeId id);
const char* palette_label(ThemeId id, int index);
void set_palette(int index);
int palette_index();

constexpr int kMinColumns = 4, kMaxColumns = 7, kDefaultColumns = 5;
void set_grid_columns(int cols);
int grid_columns();

enum class StoreLayout {
    Grid,
    Hero,
    Dense,
};
struct Style {
    bool classic;
    StoreLayout layout;
    int cols, rows, box_w, col_pitch, row_pitch;
    float focus_zoom;
    int cover_radius;
    int ring, ring_gap;
    bool captions;
    bool title_on_art;
    bool grid_backdrop;
    gfx::Color cta, cta_text;
    bool cases = false;
};
const Style& style();

struct GridFit {
    int cols = 0, box_w = 0, col_pitch = 0, row_pitch = 0;
};
GridFit fit_grid(int width, int cols);

}
