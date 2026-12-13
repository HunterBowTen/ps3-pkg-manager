#include "ui/diagnostics.h"

#include <stdio.h>

#include <algorithm>
#include <vector>

#include "core/text.h"
#include "gfx/font.h"
#include "ui/app.h"
#include "ui/context.h"
#include "ui/i18n.h"
#include "ui/theme.h"

namespace ui {

namespace {
constexpr const char* kNames[] = {"off", "compact", "full"};
constexpr const char* kLabels[] = {N_("Off"), N_("Compact"), N_("Full")};
constexpr int kModes = 3;
constexpr int kPanelAlpha = 235;

struct Cell {
    std::string label, value;
    gfx::Color color;
};

gfx::Color heat_color(int c) {
    const Theme& t = theme();
    return c >= Diagnostics::kHotC ? t.error : c >= Diagnostics::kWarmC ? t.warning : t.text;
}

std::string degrees(int c, bool unit) { return std::to_string(c) + (unit ? "\xC2\xB0""C" : "\xC2\xB0"); }

std::string milliseconds(uint64_t us) {
    char text[24];
    snprintf(text, sizeof text, "%.1f ms", us / 1000.0);
    return text;
}

std::string speed(uint64_t bps) { return lib::format_bytes(bps) + "/s"; }

bool moving(const Diagnostics::Reading& r) { return r.fps >= Diagnostics::kMovingFps; }

std::string network(const pal::Vitals& v) {
    switch (v.link) {
        case pal::Link::Wired: return T("Wired");
        case pal::Link::Wireless: return v.signal_percent >= 0 ? "Wi-Fi " + std::to_string(v.signal_percent) + "%" : "Wi-Fi";
        case pal::Link::Offline: return T("Not connected");
        case pal::Link::Unknown: break;
    }
    return std::string();
}
}

DiagnosticsMode diagnostics_mode(const std::string& name) {
    for (int i = 0; i < kModes; ++i)
        if (name == kNames[i]) return (DiagnosticsMode)i;
    return DiagnosticsMode::Off;
}

const char* diagnostics_name(DiagnosticsMode mode) { return kNames[(int)mode]; }
const char* diagnostics_label(DiagnosticsMode mode) { return kLabels[(int)mode]; }

DiagnosticsMode next_diagnostics(DiagnosticsMode mode, int step) {
    return (DiagnosticsMode)((((int)mode + step) % kModes + kModes) % kModes);
}

void Diagnostics::note_frame(uint64_t draw_us) {
    ++frames_;
    draw_sum_us_ += draw_us;
    recent_[recent_next_] = draw_us;
    recent_next_ = (recent_next_ + 1) % kHistory;
    recent_count_ = std::min(recent_count_ + 1, kHistory);
}

void Diagnostics::sample(uint64_t now_ms, int vblank_ms, const pal::Vitals& vitals, uint64_t free_memory,
                         uint64_t download_bps) {
    const uint64_t elapsed = std::max<uint64_t>(1, now_ms - sampled_ms_);
    reading_.fps = (int)((frames_ * 1000 + elapsed / 2) / elapsed);
    if (frames_ > 0) reading_.draw_us = draw_sum_us_ / frames_;
    reading_.budget_us = vblank_ms > 0 ? (uint64_t)vblank_ms * 1000 : kDefaultBudgetUs;
    reading_.load_percent = (int)std::min<uint64_t>(999, reading_.draw_us * 100 / reading_.budget_us);
    reading_.vitals = vitals;
    reading_.free_memory = free_memory;
    reading_.download_bps = download_bps;
    sampled_ms_ = now_ms;
    frames_ = draw_sum_us_ = 0;
}

int Diagnostics::history(uint64_t out[kHistory]) const {
    const int first = (recent_next_ - recent_count_ + kHistory) % kHistory;
    for (int i = 0; i < recent_count_; ++i) out[i] = recent_[(first + i) % kHistory];
    return recent_count_;
}

int draw_diagnostics_strip(gfx::Canvas& c, const Context& ctx, int right, int cy) {
    const Theme& t = theme();
    const Diagnostics::Reading& r = ctx.app.diagnostics().reading();
    std::vector<Cell> cells;
    if (r.vitals.cpu_c >= 0) cells.push_back({"CPU", degrees(r.vitals.cpu_c, false), heat_color(r.vitals.cpu_c)});
    if (r.vitals.rsx_c >= 0) cells.push_back({"RSX", degrees(r.vitals.rsx_c, false), heat_color(r.vitals.rsx_c)});
    cells.push_back({"", moving(r) ? std::to_string(r.fps) + " fps" : milliseconds(r.draw_us), t.text});
    if (r.download_bps > 0) cells.push_back({"", speed(r.download_bps), t.text});

    constexpr int px = 22, gap = 26, inner = 8;
    const gfx::Face face = gfx::Face::SansSemiBold;
    const int y = cy - gfx::font_metrics(face, px).line_height / 2;
    int x = right;
    for (auto cell = cells.rbegin(); cell != cells.rend(); ++cell) {
        x -= gfx::text_width(face, px, cell->value);
        gfx::draw_text(c, face, px, x, y, cell->value, cell->color == t.text ? t.muted : cell->color);
        if (!cell->label.empty()) {
            x -= inner + gfx::text_width(face, px, cell->label);
            gfx::draw_text(c, face, px, x, y, cell->label, t.faint);
        }
        x -= gap;
    }
    return right - x;
}

void draw_diagnostics_panel(gfx::Canvas& c, const Context& ctx) {
    const Theme& t = theme();
    const Metrics& m = ctx.metrics;
    const Diagnostics& d = ctx.app.diagnostics();
    const Diagnostics::Reading& r = d.reading();

    std::vector<Cell> rows;
    rows.push_back({T("Frame"), milliseconds(r.draw_us) + (moving(r) ? "  \xC2\xB7  " + std::to_string(r.fps) + " fps" : ""),
                    t.text});
    rows.push_back({T("Draw load"), std::to_string(r.load_percent) + "%", r.load_percent > 100 ? t.warning : t.text});
    if (r.vitals.cpu_c >= 0) rows.push_back({"CPU", degrees(r.vitals.cpu_c, true), heat_color(r.vitals.cpu_c)});
    if (r.vitals.rsx_c >= 0) rows.push_back({"RSX", degrees(r.vitals.rsx_c, true), heat_color(r.vitals.rsx_c)});
    if (r.vitals.fan_percent >= 0) rows.push_back({T("Fan"), std::to_string(r.vitals.fan_percent) + "%", t.text});
    if (r.free_memory != UINT64_MAX) rows.push_back({T("Free memory"), lib::format_bytes(r.free_memory), t.text});
    if (const std::string link = network(r.vitals); !link.empty()) rows.push_back({T("Network"), link, t.text});
    if (r.download_bps > 0) rows.push_back({T("Download speed"), speed(r.download_bps), t.text});

    const int px = std::max(18, m.small_px - 3), pad = px * 3 / 4;
    const gfx::Face face = gfx::Face::Sans, strong = gfx::Face::SansSemiBold;
    const int row_h = gfx::font_metrics(face, px).line_height + px / 6;
    const int graph_h = px * 2;
    int inner_w = px * 13;
    for (const auto& row : rows)
        inner_w = std::max(inner_w, gfx::text_width(face, px, row.label) + px + gfx::text_width(strong, px, row.value));
    const int bar_w = std::max(2, inner_w / Diagnostics::kHistory);
    inner_w = std::max(inner_w, bar_w * Diagnostics::kHistory);
    const int w = inner_w + 2 * pad, h = 2 * pad + graph_h + pad / 2 + (int)rows.size() * row_h;
    const gfx::Rect box{m.right - w, m.header_h + px / 2, w, h};
    c.fill_rounded(box, px / 2, gfx::with_alpha(t.bg, kPanelAlpha));

    const int gx = box.x + pad, gy = box.y + pad;
    const uint64_t top_us = r.budget_us * 2;
    c.fill({gx, gy + graph_h / 2, inner_w, 1}, gfx::with_alpha(t.muted, 90));
    c.fill({gx, gy + graph_h, inner_w, 1}, gfx::with_alpha(t.muted, 90));
    uint64_t recent[Diagnostics::kHistory];
    const int count = d.history(recent);
    for (int i = 0; i < count; ++i) {
        const int bar = std::max(1, (int)(std::min(recent[i], top_us) * (uint64_t)graph_h / top_us));
        const int bx = gx + (Diagnostics::kHistory - count + i) * bar_w;
        c.fill({bx, gy + graph_h - bar, bar_w - 1, bar}, recent[i] > r.budget_us ? t.warning : t.accent);
    }

    int y = gy + graph_h + pad / 2;
    for (const auto& row : rows) {
        gfx::draw_text(c, face, px, gx, y, row.label, t.muted);
        gfx::draw_text(c, strong, px, gx + inner_w - gfx::text_width(strong, px, row.value), y, row.value, row.color);
        y += row_h;
    }
}

}
