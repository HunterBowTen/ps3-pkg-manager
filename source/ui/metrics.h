#pragma once
#include "gfx/draw_list.h"
#include "pal/services.h"

namespace ui {

struct Profile {
    pal::Layout layout = pal::Layout::Tv;
    int width = pal::kWidth, height = pal::kHeight;
    gfx::Rect safe{48, 27, 1824, 1026};
    bool pointer = false;
    bool touch = false;
};
Profile profile_for(const pal::ScreenKind& screen);

struct Metrics {
    pal::Layout layout = pal::Layout::Tv;
    int w = 0, h = 0;
    gfx::Rect safe;

    int head_px = 34, body_px = 28, small_px = 23;

    int margin_x = 0;
    int right = 0;
    int content_w = 0;
    int header_h = 0;
    int header_cy = 0;
    int tabs_max_w = 0;
    int content_top = 0;
    int footer_top = 0;
    int footer_cy = 0;
    int toast_max_w = 0;

    int grid_y = 0;
    int list_y = 0;
    int arcade_rows = 0;
    int arcade_panel_x = 0;
    int arcade_box_w = 0;
    int strip_top = 0;

    int details_top = 0;
    int details_cover = 0;
    int details_box_w = 0;
    int details_gap = 0;
    int downloads_top = 0;
    int download_row_h = 0;
    int download_rows = 0;
    int settings_top = 0;
    int about_top = 0;

    int menu_w = 0;
    int menu_top = 0;
    int menu_row_h = 0;
    int menu_value_w = 0;
    int keyboard_pct = 100;
    int keyboard_top = 0;

    int grid_columns(int chosen) const;
    int kb(int v) const { return keyboard_pct == 100 ? v : v * keyboard_pct / 100; }
};

Metrics make_metrics(const Profile& profile);

}
