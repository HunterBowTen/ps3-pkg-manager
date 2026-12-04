#include "ui/metrics.h"

#include <algorithm>

namespace ui {

Profile profile_for(const pal::ScreenKind& screen) {
    Profile p;
    p.layout = screen.layout;
    p.width = pal::layout_width(screen.layout);
    p.height = pal::layout_height(screen.layout);
    if (screen.layout == pal::Layout::Compact) {
        p.safe = {16, 9, p.width - 32, p.height - 18};
    } else {
        p.safe = {p.width / 40, p.height / 40, p.width - 2 * (p.width / 40), p.height - 2 * (p.height / 40)};
    }
    p.pointer = screen.pointer;
    p.touch = screen.touch;
    return p;
}

Metrics make_metrics(const Profile& p) {
    Metrics m;
    m.layout = p.layout;
    m.w = p.width;
    m.h = p.height;
    m.safe = p.safe;
    const bool compact = p.layout == pal::Layout::Compact;
    m.margin_x = compact ? 48 : 96;
    m.right = m.w - m.margin_x;
    m.content_w = m.w - 2 * m.margin_x;
    m.header_h = compact ? 100 : 132;
    m.header_cy = compact ? 50 : 69;
    m.tabs_max_w = compact ? 640 : 1150;
    m.content_top = compact ? 108 : 150;
    m.footer_top = compact ? 640 : 996;
    m.footer_cy = m.footer_top + 40;
    m.toast_max_w = compact ? 1060 : 1500;

    m.grid_y = m.content_top + 64;
    m.list_y = m.content_top + 60;
    constexpr int kArcadePitch = 58;
    m.arcade_rows = std::max(3, (m.footer_top - 74 - m.list_y) / kArcadePitch);
    m.arcade_panel_x = m.right - (compact ? 420 : 544);
    m.arcade_box_w = compact ? 150 : 230;
    m.strip_top = m.footer_top - 90;

    m.details_top = m.content_top + 40;
    m.details_cover = compact ? 280 : 440;
    m.details_box_w = compact ? 250 : 400;
    m.details_gap = compact ? 40 : 64;
    m.downloads_top = m.content_top + 80;
    m.download_row_h = compact ? 140 : 150;
    m.download_rows = std::max(1, (m.footer_top - 16 - m.downloads_top) / m.download_row_h);
    m.settings_top = m.content_top + 64;
    m.about_top = m.content_top + 76;

    m.menu_w = compact ? 600 : 760;
    m.menu_top = compact ? 52 : 90;
    m.menu_row_h = compact ? 72 : 84;
    m.menu_value_w = compact ? 220 : 300;
    m.keyboard_pct = compact ? 80 : 100;
    m.keyboard_top = compact ? 40 : 140;
    return m;
}

int Metrics::grid_columns(int chosen) const {
    if (layout != pal::Layout::Compact) return chosen;
    return std::max(3, std::min(6, chosen - 1));
}

}
