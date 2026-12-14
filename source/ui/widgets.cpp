#include "ui/widgets.h"

#include <math.h>
#include <string.h>
#include <time.h>

#include <algorithm>
#include <iterator>
#include <map>
#include <string_view>

#include "core/redraw.h"
#include "core/worker.h"
#include "gfx/cover_preview.h"
#include "gfx/draw_stats.h"
#include "gfx/image_cache.h"
#include "ui/stub_glyphs.h"
#include "ui/tab_glyphs.h"
#include "pal/services.h"
#include "ui/app.h"
#include "ui/app_icon.h"
#include "ui/i18n.h"
#include "ui/sound.h"

namespace ui {

using gfx::Canvas;
using gfx::Color;
using gfx::Face;
using gfx::Rect;
using namespace pal::buttons;

namespace {
pal::Clock* g_clock = nullptr;
pal::System* g_system = nullptr;
pal::Input* g_input = nullptr;
}

void bind_widgets(pal::Clock& clock, pal::System& system, pal::Input& input) {
    g_clock = &clock;
    g_system = &system;
    g_input = &input;
}

namespace {
bool has_glow() { return theme_id() == ThemeId::Ps3 || theme_id() == ThemeId::Psp; }
int glow_top(int height) { return height * 58 / 100; }
int glow_h(int height) { return height / 7; }
constexpr int kGlowAlpha = 22;
}

void draw_background(Canvas& c) {
    const Theme& t = theme();
    c.fill_vgradient({0, 0, c.width(), c.height()}, t.bg_top, t.bg);
    if (has_glow()) {
        const gfx::Color dark = gfx::with_alpha(gfx::rgb(0xFFFFFF), 0), lit = gfx::with_alpha(gfx::rgb(0xFFFFFF), kGlowAlpha);
        const int top = glow_top(c.height()), h = glow_h(c.height());
        c.fill_vgradient({0, top, c.width(), h}, dark, lit);
        c.fill_vgradient({0, top + h, c.width(), h}, lit, dark);
    }
}

gfx::Color background_at(int y, int height) {
    const Theme& t = theme();
    const int last = std::max(1, height - 1);
    y = std::max(0, std::min(last, y));
    gfx::Color c = gfx::mix(t.bg_top, t.bg, y * 255 / last);
    const int top = glow_top(height), h = glow_h(height);
    if (has_glow() && y >= top && y < top + 2 * h) {
        const int d = y - top, a = d < h ? kGlowAlpha * d / h : kGlowAlpha * (2 * h - d) / h;
        c = gfx::mix(c, gfx::rgb(0xFFFFFF), a);
    }
    return c;
}

std::string clock_text() {
    const pal::LocaleInfo locale = g_system->locale();
    const time_t now = time(nullptr) + locale.utc_offset_s;
    tm t{};
    gmtime_r(&now, &t);
    char text[16];
    if (locale.clock_24h) snprintf(text, sizeof text, "%02d:%02d", t.tm_hour, t.tm_min);
    else snprintf(text, sizeof text, "%d:%02d %s", (t.tm_hour + 11) % 12 + 1, t.tm_min, t.tm_hour < 12 ? "AM" : "PM");
    return text;
}

static void draw_logo(Canvas& c, int x, int y, int size) {
    const Theme& t = theme();
    const bool tile = style().classic;
    if (tile) c.fill_rounded({x, y, size, size}, size / 4, t.accent);
    const float cx = x + size / 2.f, th = tile ? size / 11.f : size / 9.f;
    const Color w = tile ? gfx::rgb(0xFFFFFF) : t.accent;
    c.line(cx, y + size * 0.2f, cx, y + size * 0.62f, th, w);
    c.line(cx - size * 0.18f, y + size * 0.45f, cx, y + size * 0.63f, th, w);
    c.line(cx + size * 0.18f, y + size * 0.45f, cx, y + size * 0.63f, th, w);
    c.line(x + size * 0.24f, y + size * 0.78f, x + size * 0.76f, y + size * 0.78f, th, w);
}

static void draw_download_icon(Canvas& c, int x, int cy, int size, Color col) {
    const float cx = x + size / 2.f, th = std::max(2.f, size / 9.f);
    c.line(cx, cy - size * 0.42f, cx, cy + size * 0.12f, th, col);
    c.line(cx - size * 0.24f, cy - size * 0.1f, cx, cy + size * 0.14f, th, col);
    c.line(cx + size * 0.24f, cy - size * 0.1f, cx, cy + size * 0.14f, th, col);
    c.line(x + size * 0.12f, cy + size * 0.4f, x + size * 0.88f, cy + size * 0.4f, th, col);
}

static int glyph_width(uint32_t button, int size) {
    const char* label = button == kStart ? g_input->labels().start : button == kSelect ? g_input->labels().select
                      : (button == kL1 || button == kR1 || button == kL2 || button == kR2 || button == kR3) ? "L1"
                      : nullptr;
    return label ? gfx::text_width(Face::SansBold, size * 52 / 100, label) + size * 2 / 3 : size;
}

namespace {
uint32_t fnv1a(std::string_view s) {
    uint32_t h = 2166136261u;
    for (char ch : s) h = (h ^ (uint8_t)ch) * 16777619u;
    return h;
}

struct RailMask {
    std::vector<uint8_t> alpha;
    int w = 0, h = 0;
    uint64_t key = 0;
};
constexpr float kWideGlyph = 1.7f;
std::map<std::string, gfx::Image> g_rail_ink;
std::map<uint64_t, RailMask> g_rail_masks;
int g_rail_px = 0;

gfx::Image trim_icon(const gfx::Image& png) {
    int x0 = png.w, y0 = png.h, x1 = -1, y1 = -1;
    for (int y = 0; y < png.h; ++y)
        for (int x = 0; x < png.w; ++x)
            if ((png.px[(size_t)y * png.w + x] >> 24) > 8) {
                x0 = std::min(x0, x);
                x1 = std::max(x1, x);
                y0 = std::min(y0, y);
                y1 = std::max(y1, y);
            }
    if (x1 < x0) return {};
    gfx::Image ink;
    ink.w = x1 - x0 + 1;
    ink.h = y1 - y0 + 1;
    ink.opaque = false;
    ink.px.resize((size_t)ink.w * ink.h);
    for (int y = 0; y < ink.h; ++y)
        std::copy_n(png.px.data() + (size_t)(y0 + y) * png.w + x0, ink.w, ink.px.data() + (size_t)y * ink.w);
    return ink;
}

const gfx::Image& rail_ink(const char* icon) {
    auto [it, fresh] = g_rail_ink.try_emplace(icon);
    gfx::Image png;
    if (!fresh || !gfx::decode_image(tab_glyph_png(icon), png)) return it->second;
    it->second = trim_icon(png);
    return it->second;
}

void draw_app_logo(Canvas& c, const Context& ctx, int cx, int cy, int size) {
    const auto catalog = ctx.store.catalog();
    const int index = catalog ? app_icon_index(catalog->config().app_icon) : 0;
    static std::map<int, gfx::Image> logos;
    auto [it, fresh] = logos.try_emplace(index);
    if (fresh) {
        std::string bytes;
        gfx::Image png;
        if (read_app_icon(ctx, app_icons()[index].key, bytes) && gfx::decode_image(bytes, png)) {
            const gfx::Image ink = trim_icon(png);
            if (!ink.empty()) it->second = gfx::fit_image(ink, size, size);
        }
    }
    const gfx::Image& logo = it->second;
    if (logo.empty()) draw_logo(c, cx - size / 2, cy - size / 2, size);
    else c.draw_image(logo, cx - logo.lw() / 2, cy - logo.lh() / 2);
}

const RailMask* rail_mask(const char* icon, int px) {
    if (px <= 0) return nullptr;
    if (px != g_rail_px) {
        g_rail_masks.clear();
        g_rail_px = px;
    }
    const uint32_t hash = fnv1a(icon);
    auto [it, fresh] = g_rail_masks.try_emplace(hash);
    RailMask& mask = it->second;
    if (fresh) {
        mask.key = (0xFDull << 56) | ((uint64_t)(px & 0xFFFF) << 32) | hash;
        const gfx::Image& ink = rail_ink(icon);
        const int box = px * 5 / 6;
        const gfx::Image scaled = gfx::fit_image(ink, (int)lroundf(box * kWideGlyph), box);
        mask.w = scaled.w;
        mask.h = scaled.h;
        mask.alpha.resize(scaled.px.size());
        for (size_t i = 0; i < scaled.px.size(); ++i) mask.alpha[i] = (uint8_t)(scaled.px[i] >> 24);
    }
    return mask.alpha.empty() ? nullptr : &mask;
}

void draw_tab_glyph(Canvas& c, const char* icon, int cx, int cy, int size, Color color) {
    const RailMask* mask = rail_mask(icon, c.px(size));
    if (!mask) return;
    c.blend_mask(c.px(cx) - mask->w / 2, c.px(cy) - mask->h / 2, mask->alpha.data(), mask->w, mask->h, mask->w, color,
                 mask->key);
}

constexpr float kRailTauMs = 60.f;

struct RailState {
    std::vector<const char*> icons;
    std::vector<float> open;
    int active = -2;
    uint64_t last_ms = 0;
};
RailState g_rail;

void ease_rail(const std::vector<TabInfo>& tabs, int active) {
    const uint64_t now = g_clock->now_ms();
    const int n = (int)tabs.size();
    const bool same = g_rail.icons.size() == tabs.size() &&
                      std::equal(tabs.begin(), tabs.end(), g_rail.icons.begin(),
                                 [](const TabInfo& tab, const char* icon) { return !strcmp(tab.icon, icon); });
    if (!same) {
        g_rail.icons.clear();
        for (const TabInfo& tab : tabs) g_rail.icons.push_back(tab.icon);
        g_rail.open.assign(n, 0.f);
        if (active >= 0) g_rail.open[active] = 1.f;
        g_rail.active = active;
        g_rail.last_ms = now;
        return;
    }
    if (active != g_rail.active) {
        g_rail.active = active;
        g_rail.last_ms = now;
    }
    const float k = 1.f - expf(-(float)std::min<uint64_t>(now - g_rail.last_ms, 1000) / kRailTauMs);
    g_rail.last_ms = now;
    bool moving = false;
    for (int i = 0; i < n; ++i) {
        const float target = i == active ? 1.f : 0.f;
        float& o = g_rail.open[i];
        o += (target - o) * k;
        if (fabsf(target - o) < 0.01f) o = target;
        else moving = true;
    }
    if (moving) {
        note_motion();
        lib::request_redraw();
    }
}

struct RailLook {
    int label_px, label_gap, label_drop, divider, min_pitch, max_pitch, min_glyph, max_glyph;
    int pill_inset, pill_pad, pill_radius, hint_size, hint_gap;
};
constexpr RailLook kRailTv{21, 6, 5, 18, 52, 92, 34, 44, 16, 4, 16, 26, 22};
constexpr RailLook kRailCompact{17, 4, 3, 12, 44, 64, 26, 34, 12, 3, 12, 22, 18};

void draw_rail(Canvas& c, const Context& ctx, int active) {
    const Theme& t = theme();
    const Metrics& m = ctx.metrics;
    const RailLook& look = m.layout == pal::Layout::Compact ? kRailCompact : kRailTv;
    const std::vector<TabInfo> tabs = tab_list(ctx);
    const int n = (int)tabs.size();
    if (active >= n) active = -1;
    ease_rail(tabs, active);
    const std::vector<float>& open = g_rail.open;

    const int label_h = gfx::font_metrics(Face::SansSemiBold, look.label_px).line_height + look.label_gap;
    const int stores = (int)std::count_if(tabs.begin(), tabs.end(), [](const TabInfo& tab) { return tab.store; });
    const int avail = m.rail_bottom - m.content_top;
    const int pitch = std::max(look.min_pitch, std::min(look.max_pitch, (avail - label_h - look.divider) / n));
    const int glyph = std::max(look.min_glyph, std::min(look.max_glyph, pitch * 64 / 100));

    std::vector<float> top(n), height(n);
    float y = 0, weight = 0, pill_y = 0, pill_h = 0;
    for (int i = 0; i < n; ++i) {
        if (i == stores) y += look.divider;
        top[i] = y;
        height[i] = pitch + open[i] * label_h;
        y += height[i];
        weight += open[i];
        pill_y += open[i] * top[i];
        pill_h += open[i] * height[i];
    }
    const float total = y;
    const bool lit = weight > 0.01f;
    if (lit) {
        pill_y /= weight;
        pill_h /= weight;
    }
    int offset = 0;
    if (total > avail) {
        const float centre = lit ? pill_y + pill_h / 2 : 0.f;
        offset = (int)std::max(0.f, std::min(total - avail, centre - avail / 2.f));
    }

    const int left = m.rail_cx - m.rail_w / 2, list_top = m.content_top - offset;
    const Rect clip{0, m.content_top, m.margin_x - 8, avail};
    const Color on = style().cta, off = t.muted;
    c.push_clip(clip);
    if (lit) {
        const int pw = m.rail_w - look.pill_inset;
        const int py = list_top + (int)lroundf(pill_y) + look.pill_pad, ph = (int)lroundf(pill_h) - 2 * look.pill_pad;
        c.fill_rounded({m.rail_cx - pw / 2, py, pw, ph}, look.pill_radius,
                       gfx::with_alpha(t.text, (int)(22 * std::min(1.f, weight))));
    }
    const int dy = list_top + (int)lroundf(top[stores]) - look.divider / 2 - 1;
    c.fill({m.rail_cx - 18, dy, 36, 2}, gfx::with_alpha(t.text, 40));
    for (int i = 0; i < n; ++i) {
        const int y0 = list_top + (int)lroundf(top[i]), y1 = list_top + (int)lroundf(top[i] + height[i]);
        const Rect hit = Rect{left, y0, m.rail_w, y1 - y0}.intersect(clip);
        if (!hit.empty()) ctx.app.add_target(hit, i);
        if (y1 < clip.y || y0 > clip.bottom()) continue;
        const int gy = y0 + pitch / 2;
        draw_tab_glyph(c, tabs[i].icon, m.rail_cx, gy, glyph, gfx::mix(off, on, (int)(open[i] * 255)));
        if (open[i] <= 0.02f) continue;
        std::string label = T(tabs[i].name);
        int px = look.label_px;
        const int room = m.rail_w - 12;
        while (px > 14 && gfx::text_width(Face::SansSemiBold, px, label) > room) --px;
        label = gfx::ellipsize(Face::SansSemiBold, px, label, room);
        const int lw = gfx::text_width(Face::SansSemiBold, px, label);
        const int ly = gy + glyph / 2 + look.label_drop + (look.label_px - px) / 2;
        gfx::draw_text(c, Face::SansSemiBold, px, m.rail_cx - lw / 2, ly, label,
                       gfx::with_alpha(on, (int)(open[i] * 255)));
    }
    c.pop_clip();

    const int hx = m.rail_cx - glyph_width(kL1, look.hint_size) / 2;
    draw_button_glyph(c, kL1, hx, m.content_top - look.hint_gap, look.hint_size);
    const int end = m.content_top + (int)std::min<float>(avail, total - offset);
    draw_button_glyph(c, kR1, hx, end + look.hint_gap, look.hint_size);
}
}

void draw_header(Canvas& c, const Context& ctx, int active) {
    const Theme& t = theme();
    const Metrics& m = ctx.metrics;
    const int cy = m.header_cy;
    c.fill_vgradient({0, 0, c.width(), m.header_h + 10}, gfx::with_alpha(t.bg, 235), gfx::with_alpha(t.bg, 0));
    draw_rail(c, ctx, active >= 0 ? active : ctx.app.root_tab());

    constexpr int logo = 50;
    draw_app_logo(c, ctx, m.rail_cx, cy, logo);
    const int name_x = m.rail_cx + logo / 2 + 16;
    const int name_w = gfx::draw_text(c, Face::SansBold, 40, name_x, cy - 27, "PKG ", t.text);
    gfx::draw_text(c, Face::SansBold, 40, name_x + name_w, cy - 27, "Manager", t.accent);

    const auto cache = ctx.store.prefetch().progress();
    if (cache.running && cache.total > 0) {
        const int bar_y = m.header_h - 8;
        c.fill({0, bar_y, c.width(), 4}, gfx::with_alpha(t.text, 30));
        c.fill({0, bar_y, (int)((uint64_t)c.width() * std::min(cache.done, cache.total) / cache.total), 4}, t.accent);
    }

    const std::string clock = clock_text();
    const int cw = gfx::text_width(Face::SansSemiBold, 28, clock);
    int rx = m.right - cw;
    gfx::draw_text(c, Face::SansSemiBold, 28, rx, cy - gfx::font_metrics(Face::SansSemiBold, 28).line_height / 2, clock,
                   t.text);
    const int running = ctx.store.downloads().active();
    if (running > 0) {
        const std::string n = std::to_string(running);
        const int nw = gfx::text_width(Face::SansBold, 24, n);
        rx -= 40 + nw;
        gfx::draw_text(c, Face::SansBold, 24, rx + 30, cy - gfx::font_metrics(Face::SansBold, 24).line_height / 2, n,
                       t.accent);
        draw_download_icon(c, rx, cy, 26, t.accent);
    } else if (lib::jobs_in_flight() > 0) {
        draw_spinner(c, rx - 36, cy, 11);
        rx -= 47;
    }
    if (ctx.app.diagnostics_mode() == DiagnosticsMode::Compact) draw_diagnostics_strip(c, ctx, rx - 32, cy);
}

int draw_button_glyph(Canvas& c, uint32_t button, int x, int cy, int size) {
    const Theme& t = theme();
    const int r = size / 2;
    const int cx = x + r;
    const bool discs = style().classic;
    const Color ring = discs ? t.text : t.muted;
    auto disc = [&] {
        if (discs) c.fill_circle(cx, cy, r, gfx::rgb(0x2B3446));
        else c.stroke_circle(cx, cy, r - 1, std::max(2, size / 16), gfx::with_alpha(t.muted, 120));
    };
    auto ink = [&](Color own) { return discs ? own : t.muted; };
    switch (button) {
        case kCross: {
            disc();
            const float d = r * 0.42f;
            c.line(cx - d, cy - d, cx + d, cy + d, size / 10.f, ink(gfx::rgb(0x8FB4FF)));
            c.line(cx - d, cy + d, cx + d, cy - d, size / 10.f, ink(gfx::rgb(0x8FB4FF)));
            return size;
        }
        case kCircle:
            disc();
            c.stroke_circle(cx, cy, (int)(r * 0.55f), std::max(2, size / 11), ink(gfx::rgb(0xFF7B88)));
            return size;
        case kSquare: {
            disc();
            const int s = (int)(r * 0.95f);
            c.stroke_rounded({cx - s / 2, cy - s / 2, s, s}, 2, std::max(2, size / 11), ink(gfx::rgb(0xF5A3D7)));
            return size;
        }
        case kTriangle: {
            disc();
            const float s = r * 0.55f, th = size / 11.f;
            const Color g = ink(gfx::rgb(0x5FD3B8));
            c.line(cx, cy - s, cx - s * 0.95f, cy + s * 0.65f, th, g);
            c.line(cx - s * 0.95f, cy + s * 0.65f, cx + s * 0.95f, cy + s * 0.65f, th, g);
            c.line(cx + s * 0.95f, cy + s * 0.65f, cx, cy - s, th, g);
            return size;
        }
        default: {
            const char* label = button == kL1 ? "L1" : button == kR1 ? "R1" : button == kL2 ? "L2" : button == kR2 ? "R2"
                              : button == kR3 ? "R3" : button == kStart ? g_input->labels().start : button == kSelect ? g_input->labels().select
                              : nullptr;
            if (label) {
                const int px = size * 52 / 100;
                const int w = gfx::text_width(Face::SansBold, px, label) + size * 2 / 3;
                if (discs) c.fill_rounded({x, cy - r, w, size}, size / 4, gfx::rgb(0x2B3446));
                else c.stroke_rounded({x, cy - r, w, size}, size / 4, std::max(2, size / 16), gfx::with_alpha(t.muted, 120));
                gfx::draw_text(c, Face::SansBold, px, x + size / 3, cy - gfx::font_metrics(Face::SansBold, px).line_height / 2,
                               label, discs ? gfx::rgb(0xDDE3EE) : t.muted);
                return w;
            }
            disc();
            const int arm = size / 6, len = (int)(r * 0.75f);
            c.fill({cx - arm / 2, cy - len, arm, len * 2}, ring);
            c.fill({cx - len, cy - arm / 2, len * 2, arm}, ring);
            const Color hi = discs ? theme().accent : t.text;
            if (button & kUp) c.fill({cx - arm / 2, cy - len, arm, len / 2}, hi);
            if (button & kDown) c.fill({cx - arm / 2, cy + len / 2, arm, len / 2}, hi);
            if (button & kLeft) c.fill({cx - len, cy - arm / 2, len / 2, arm}, hi);
            if (button & kRight) c.fill({cx + len / 2, cy - arm / 2, len / 2, arm}, hi);
            return size;
        }
    }
}

void draw_footer(Canvas& c, const Metrics& m, const std::vector<Hint>& hints, App* app, const FooterNote& note) {
    const Theme& t = theme();
    c.fill_vgradient({0, m.footer_top - 30, c.width(), c.height() - m.footer_top + 30}, gfx::with_alpha(t.bg, 0),
                     gfx::with_alpha(t.bg, 235));
    const int px = 25, size = 38, cy = m.footer_cy;
    constexpr int kMaxHints = 10;
    std::string labels[kMaxHints];
    int label_w[kMaxHints], glyph_w[kMaxHints], shown[kMaxHints];
    int n = std::min((int)hints.size(), kMaxHints), gap = 44, total = 0;
    const auto face = [&](int i) { return hints[i].primary ? Face::SansSemiBold : Face::Sans; };
    for (int i = 0; i < n; ++i) {
        labels[i] = T(hints[i].label);
        label_w[i] = gfx::text_width(face(i), px, labels[i]);
        glyph_w[i] = glyph_width(hints[i].button, size);
        shown[i] = i;
    }
    const auto measure = [&] {
        total = 0;
        bool split = false;
        for (int k = 0; k < n; ++k) {
            total += label_w[shown[k]] + glyph_w[shown[k]] + 12 + (k ? gap : 0);
            split = split || hints[shown[k]].subject;
        }
        if (split) total += gap;
    };
    measure();
    const int note_w = note.text.empty() ? 0 : gfx::text_width(Face::Sans, px, note.text);
    const int reserve = note.warn && note_w ? note_w + 2 * 28 : 0;
    while (total + reserve > m.content_w && gap > 20) {
        gap -= 4;
        measure();
    }
    while (total + reserve > m.content_w && n > 1) {
        int drop = n - 1;
        for (int k = n - 1; k >= 0; --k)
            if (!hints[shown[k]].primary) {
                drop = k;
                break;
            }
        for (int k = drop; k + 1 < n; ++k) shown[k] = shown[k + 1];
        --n;
        measure();
    }
    const bool targets = app && (app->profile().pointer || app->profile().touch);
    const int text_y = cy - gfx::font_metrics(Face::Sans, px).line_height / 2;
    const auto draw = [&](int i, int x) {
        draw_button_glyph(c, hints[i].button, x, cy, size);
        gfx::draw_text(c, face(i), px, x + glyph_w[i] + 12, text_y, labels[i], hints[i].primary ? t.text : t.muted);
        const int w = glyph_w[i] + 12 + label_w[i];
        if (targets) app->add_hint_target({x - gap / 2, cy - 30, w + gap, 60}, hints[i].button);
        return w;
    };
    int right = m.right, left = m.margin_x;
    for (int k = 0; k < n; ++k) {
        const int i = shown[k];
        if (hints[i].subject) {
            left += draw(i, left) + gap;
        } else {
            right -= glyph_w[i] + 12 + label_w[i];
            draw(i, right);
            right -= gap;
        }
    }
    if (note.text.empty()) return;
    const int nw = note_w;
    const int from = left == m.margin_x ? left : left - gap + 28, to = right + gap - 28;
    int nx = (m.margin_x + m.right - nw) / 2;
    if (nx < from || nx + nw > to) nx = (from + to - nw) / 2;
    if (nx < from && !note.warn) return;
    if (nx < from) nx = from;
    gfx::draw_text(c, Face::Sans, px, nx, text_y, note.text, note.warn ? t.error : t.muted);
}

namespace {
bool g_covers_passing = false;
}

void set_covers_passing(bool on) { g_covers_passing = on; }
bool covers_passing() { return g_covers_passing; }

const gfx::Image* cover_image(const std::string& art, int w, int h, gfx::Fit fit, bool texture_only) {
    if (art.empty()) return nullptr;
    if (g_covers_passing) return gfx::image_peek(art, w, h, fit);
    return texture_only ? gfx::image_get_texture(art, w, h, fit) : gfx::image_get(art, w, h, fit);
}

void draw_spinner(Canvas& c, int cx, int cy, int radius) {
    const Theme& t = theme();
    const double phase = (double)((g_clock->now_ms() % 1200) / 120) * 2 * M_PI / 10;
    for (int i = 0; i < 10; ++i) {
        const double a = phase + i * 2 * M_PI / 10;
        const int alpha = 40 + i * 215 / 9;
        c.fill_circle(cx + (int)(cos(a) * radius), cy + (int)(sin(a) * radius), std::max(2, radius / 5),
                      gfx::with_alpha(t.accent, alpha));
    }
}

void draw_loading(Canvas& c, const Metrics& m, const Rect& area, const std::string& text) {
    const Theme& t = theme();
    const std::string label = T(text);
    const int cy = area.y + area.h / 2 - 30;
    draw_spinner(c, area.x + area.w / 2, cy, 28);
    const int w = gfx::text_width(Face::Sans, m.body_px, label);
    gfx::draw_text(c, Face::Sans, m.body_px, area.x + (area.w - w) / 2, cy + 52, label, t.muted);
}

void draw_message(Canvas& c, const Metrics& m, const Rect& area, const std::string& heading, const std::string& text,
                  bool error) {
    const Theme& t = theme();
    const std::string title = T(heading), body = T(text);
    const int width = std::min(std::min(area.w, 1100), m.content_w);
    const auto lines = gfx::wrap_text(Face::Sans, m.body_px, body, width, 10);
    const int line_h = gfx::font_metrics(Face::Sans, m.body_px).line_height + 6;
    const int height = 70 + (int)lines.size() * line_h;
    int y = area.y + (area.h - height) / 2;
    const int tw = gfx::text_width(Face::SansBold, m.head_px, title);
    gfx::draw_text(c, Face::SansBold, m.head_px, area.x + (area.w - tw) / 2, y, title, error ? t.error : t.text);
    y += 70;
    for (const auto& line : lines) {
        const int lw = gfx::text_width(Face::Sans, m.body_px, line);
        gfx::draw_text(c, Face::Sans, m.body_px, area.x + (area.w - lw) / 2, y, line, t.muted);
        y += line_h;
    }
}

void draw_progress(Canvas& c, const Rect& r, float value, Color color) {
    const Theme& t = theme();
    c.fill_rounded(r, r.h / 2, gfx::with_alpha(t.text, 40));
    const int w = (int)(r.w * std::max(0.f, std::min(1.f, value)));
    if (w > 0) c.fill_rounded({r.x, r.y, std::max(w, r.h), r.h}, r.h / 2, color ? color : t.accent);
}

void draw_scrollbar(Canvas& c, const Rect& track, int first, int visible, int total) {
    if (total <= visible || total <= 0) return;
    const Theme& t = theme();
    c.fill_rounded(track, track.w / 2, gfx::with_alpha(t.text, 30));
    if (c.gpu()) c.flush();
    const int h = std::max(track.w * 3, track.h * visible / total);
    const int y = track.y + (int)((int64_t)(track.h - h) * first / std::max(1, total - visible));
    c.fill_rounded({track.x, y, track.w, h}, track.w / 2, gfx::with_alpha(t.text, 140));
    if (c.gpu()) c.flush();
}

int chip_width(const std::string& text, int px) { return gfx::text_width(Face::SansSemiBold, px, text) + px; }

namespace {
struct Ticker { uint64_t start = 0, frame = 0; };
std::map<std::string, Ticker> g_tickers;
uint64_t g_ticker_until = 0, g_ticker_frame = 1;
constexpr int kTickerPauseMs = 1500;
constexpr int kTickerRounds = 2;
constexpr int kTickerSpeed = 70;
constexpr int kTickerGap = 80;
}

void draw_ticker(Canvas& c, Face face, int px, int x, int y, int max_w, const std::string& text, Color color, bool active) {
    const int tw = gfx::text_width(face, px, text);
    if (tw <= max_w || max_w <= 0) {
        gfx::draw_text(c, face, px, x, y, text, color);
        return;
    }
    if (!active) {
        gfx::draw_text(c, face, px, x, y, gfx::ellipsize(face, px, text, max_w), color);
        return;
    }
    const uint64_t now = g_clock->now_ms();
    if (g_tickers.size() > 64)
        for (auto it = g_tickers.begin(); it != g_tickers.end();)
            it = it->second.frame + 2 < g_ticker_frame ? g_tickers.erase(it) : std::next(it);
    Ticker& t = g_tickers[text];
    if (t.frame + 1 < g_ticker_frame) t.start = now;
    t.frame = g_ticker_frame;
    const int cycle = tw + kTickerGap;
    const uint64_t round_ms = kTickerPauseMs + (uint64_t)cycle * 1000 / kTickerSpeed;
    const uint64_t elapsed = now - t.start;
    if (elapsed >= round_ms * kTickerRounds) {
        gfx::draw_text(c, face, px, x, y, gfx::ellipsize(face, px, text, max_w), color);
        return;
    }
    const uint64_t into = elapsed % round_ms;
    const int offset = into < (uint64_t)kTickerPauseMs ? 0 : (int)((into - kTickerPauseMs) * kTickerSpeed / 1000);
    const int line_h = gfx::font_metrics(face, px).line_height;
    c.push_clip({x, y - line_h / 4, max_w, line_h * 3 / 2});
    gfx::draw_text(c, face, px, x - offset, y, text, color);
    if (offset > 0) gfx::draw_text(c, face, px, x - offset + cycle, y, text, color);
    c.pop_clip();
    g_ticker_until = now + 300;
}

bool tickers_animating() { return g_clock->now_ms() < g_ticker_until; }

namespace {
uint64_t g_motion_until = 0;
}

void note_motion() { g_motion_until = g_clock->now_ms() + 50; }
bool motion_noted() { return g_clock->now_ms() < g_motion_until; }

void tickers_new_frame() { ++g_ticker_frame; }

int draw_chip(Canvas& c, int x, int y, const std::string& text, Color fg, Color bg, int px) {
    const int w = chip_width(text, px), h = px * 3 / 2 + 4;
    c.fill_rounded({x, y, w, h}, h / 2, bg);
    gfx::draw_text(c, Face::SansSemiBold, px, x + px / 2, y + (h - gfx::font_metrics(Face::SansSemiBold, px).line_height) / 2,
                   text, fg);
    return w;
}

const char* box_label(BoxStyle style) {
    switch (style) {
    case BoxStyle::PS1: return "PS1";
    case BoxStyle::PS2: return "PS2";
    case BoxStyle::PSP: return "PSP";
    default: return "PS3";
    }
}

namespace {
struct CoverStub {
    Color top, bottom, text;
};
CoverStub cover_stub(BoxStyle style) {
    switch (style) {
    case BoxStyle::PS1: return {gfx::rgb(0x55585F), gfx::rgb(0x26282C), gfx::rgb(0xF2F3F5)};
    case BoxStyle::PS2: return {gfx::rgb(0x2E4F9E), gfx::rgb(0x14275A), gfx::rgb(0xF2F4F8)};
    case BoxStyle::PSP: return {gfx::rgb(0xD3D7DE), gfx::rgb(0x9EA5B0), gfx::rgb(0x1C1F24)};
    default: return {gfx::rgb(0x4B505A), gfx::rgb(0x202328), gfx::rgb(0xF2F4F8)};
    }
}
}

void draw_game_box(Canvas& c, const Rect& r, const std::string& art, const std::string& title, BoxStyle style,
                   bool shadow, const char* tag, int art_box_w) {
    const int radius = std::max(4, r.w / 28);
    if (shadow) {
        const Rect covered{r.x + radius, r.y + radius, r.w - 2 * radius, r.h - 2 * radius};
        for (int i = 3; i >= 1; --i)
            c.fill_rounded_except({r.x - i * 2 + 4, r.y + i * 3 + 4, r.w + i * 4 - 8, r.h}, radius + i * 2,
                                  gfx::with_alpha(gfx::rgb(0x000000), 34), covered);
    }
    struct Look { Color body, band_top, band_bottom, label, rule; int shine; };
    Look look;
    switch (style) {
    case BoxStyle::PS1:
        look = {gfx::rgb(0x7A7D85), gfx::rgb(0x2C2E33), gfx::rgb(0x111214), gfx::rgb(0xF2F3F5), gfx::rgb(0x55585E), 60};
        break;
    case BoxStyle::PS2:
        look = {gfx::rgb(0x121419), gfx::rgb(0x2B2F38), gfx::rgb(0x07080B), gfx::rgb(0xFFFFFF), gfx::rgb(0x3A3F4A), 45};
        break;
    case BoxStyle::PSP:
        look = {gfx::rgb(0xE4E7EC), gfx::rgb(0x1C1D21), gfx::rgb(0x050506), gfx::rgb(0xFFFFFF), gfx::rgb(0x8C929C), 80};
        break;
    default:
        look = {gfx::rgb(0x3A3E46), gfx::rgb(0xE2E5EA), gfx::rgb(0x9DA2AB), gfx::rgb(0x111318), gfx::rgb(0x6E737C), 55};
        break;
    }
    c.fill_rounded(r, radius, look.body);
    const int f = std::max(3, r.w * 3 / 100);
    const int band = std::max(14, r.w * 135 / 1000);
    const Rect insert{r.x + f, r.y + f, r.w - 2 * f, r.h - 2 * f};
    const Rect band_r{insert.x, insert.y, insert.w, band};
    c.fill_vgradient(band_r, look.band_top, look.band_bottom);
    const int lpx = std::max(10, band * 64 / 100);
    const int ly = band_r.y + (band - gfx::font_metrics(Face::SansBold, lpx).line_height) / 2;
    std::string label = box_label(style);
    if (tag && *tag) label += std::string(" \xC2\xB7 ") + tag;
    label = gfx::ellipsize(Face::SansBold, lpx, label, band_r.w - band * 8 / 10);
    gfx::draw_text(c, Face::SansBold, lpx, band_r.x + band * 4 / 10, ly, label, look.label);
    c.fill({band_r.x, band_r.bottom() - 1, band_r.w, 1}, look.rule);

    const Rect window{insert.x, insert.y + band, insert.w, insert.h - band};
    int ask_w = window.w, ask_h = window.h;
    if (art_box_w > 0 && art_box_w != r.w) {
        const int bh = box_height(art_box_w);
        const int af = std::max(3, art_box_w * 3 / 100), aband = std::max(14, art_box_w * 135 / 1000);
        ask_w = art_box_w - 2 * af;
        ask_h = bh - 2 * af - aband;
    }
    const gfx::Image* img = cover_image(art, ask_w, ask_h, gfx::Fit::Cover, true);
    if (img && (ask_w != window.w || ask_h != window.h)) {
        const float k = (float)window.w / ask_w;
        const int dw = (int)lroundf(img->lw() * k), dh = (int)lroundf(img->lh() * (float)window.h / ask_h);
        c.push_clip(window);
        c.draw_image_in(*img, {window.x + (window.w - dw) / 2, window.y + (window.h - dh) / 2, dw, dh});
        c.pop_clip();
    } else if (img) {
        c.push_clip(window);
        c.draw_image(*img, window.x + (window.w - img->lw()) / 2, window.y + (window.h - img->lh()) / 2);
        c.pop_clip();
    } else if (const gfx::Image* preview = gfx::preview_get(art)) {
        if (c.gpu()) c.flush();
        c.draw_image_in(*preview, window);
    } else {
        gfx::draw_stats::SectionScope timed(gfx::draw_stats::kSecPlaceholders);
        const CoverStub stub = cover_stub(style);
        if (c.gpu()) c.flush();
        c.fill_vgradient(window, stub.top, stub.bottom);
        if (c.gpu()) c.flush();
        const int px = std::max(14, window.w / 9);
        const int pad = window.w / 10;
        if (!g_covers_passing)
            gfx::draw_wrapped(c, Face::SansBold, px, window.x + pad, window.y + window.h / 5, window.w - 2 * pad, title,
                              stub.text, 4);
    }
    if (img) gfx::preview_note(art, *img);
    if (!img && c.gpu()) c.flush();
    c.fill({r.x + f / 2, r.y + radius, std::max(1, f / 2), r.h - 2 * radius}, gfx::with_alpha(gfx::rgb(0xFFFFFF), look.shine));
}

namespace {
void draw_generated_cover(Canvas& c, const Rect& window, const std::string& title, const BoxStyle* platform,
                          bool with_title) {
    gfx::draw_stats::SectionScope timed(gfx::draw_stats::kSecPlaceholders);
    const uint32_t hash = fnv1a(title);
    static const Color palette[] = {gfx::rgb(0x2B3138), gfx::rgb(0x3A3128), gfx::rgb(0x223833), gfx::rgb(0x40302A),
                                    gfx::rgb(0x263440), gfx::rgb(0x33362A), gfx::rgb(0x3D2C30), gfx::rgb(0x2A3A3E)};
    const CoverStub stub = platform ? cover_stub(*platform)
                                 : CoverStub{gfx::mix(palette[hash % 8], gfx::rgb(0xFFFFFF), 24), palette[hash % 8],
                                             gfx::rgb(0xF2F4F8)};
    if (c.gpu()) c.flush();
    c.fill_vgradient(window, stub.top, stub.bottom);
    if (c.gpu()) c.flush();
    const int px = std::max(22, window.w / 9);
    const int pad = window.w / 10;
    if (with_title && (!g_covers_passing || !style().captions))
        gfx::draw_wrapped(c, Face::SansBold, px, window.x + pad, window.y + window.h / 6, window.w - 2 * pad, title,
                          stub.text, 4);
}
constexpr int kStubWavesMinWidth = 120;

void draw_homebrew_stub(Canvas& c, const Rect& r, const std::string& title, const std::string& category,
                        bool with_title) {
    gfx::draw_stats::SectionScope timed(gfx::draw_stats::kSecPlaceholders);
    const uint32_t hash = fnv1a(title);
    if (c.gpu()) c.flush();
    c.fill_vgradient(r, gfx::rgb(0x1B3A60), gfx::rgb(0x0E1F36));
    const float phase = (float)(hash % 628) / 100.f;
    const int step = std::max(2, r.w / 80), thick = std::max(1, r.w / 110);
    const bool waves = !g_covers_passing && r.w >= kStubWavesMinWidth;
    for (int wave = 0; waves && wave < 2; ++wave) {
        const float base = r.h * (wave ? 0.74f : 0.64f), amp = r.h * (wave ? 0.06f : 0.08f);
        const Color col = gfx::with_alpha(gfx::rgb(0xFFFFFF), wave ? 30 : 48);
        for (int x = 0; x < r.w; x += step) {
            const float t = (float)x / std::max(1, r.w);
            const int y = (int)lroundf(base + amp * sinf(t * 5.2f + phase + wave * 1.3f));
            c.fill({r.x + x, r.y + y, step, thick}, col);
        }
    }
    const int px = std::max(14, r.w / 11);
    const int line_h = std::max(1, gfx::font_metrics(Face::SansSemiBold, px).line_height);
    const std::vector<std::string> lines =
        with_title ? gfx::wrap_text(Face::SansSemiBold, px, title, r.w * 84 / 100, 2) : std::vector<std::string>{};
    const int side = r.w * 34 / 100;
    const int block = side + (lines.empty() ? 0 : r.h / 16 + (int)lines.size() * line_h);
    int y = r.y + (r.h - block) / 2;
    if (const gfx::Image* glyph = ui::homebrew_glyph(category)) c.draw_image_in(*glyph, {r.x + (r.w - side) / 2, y, side, side});
    y += side + r.h / 16;
    for (const std::string& line : lines) {
        gfx::draw_text(c, Face::SansSemiBold, px, r.x + (r.w - gfx::text_width(Face::SansSemiBold, px, line)) / 2, y,
                       line, gfx::rgb(0xDCE6F2));
        y += line_h;
    }
}
}

namespace {
Color edge_colour(const gfx::Image& img, bool sides) {
    const int slot = sides ? 1 : 0;
    if (img.edge_known & (1 << slot)) return img.edge[slot];
    if (img.px.empty()) return gfx::rgb(0x050505);
    uint64_t sum[3] = {0, 0, 0}, n = 0;
    auto add = [&](uint32_t p) {
        sum[0] += (p >> 16) & 255;
        sum[1] += (p >> 8) & 255;
        sum[2] += p & 255;
        ++n;
    };
    if (sides)
        for (int y = 0; y < img.h; y += 2) {
            add(img.px[(size_t)y * img.w]);
            add(img.px[(size_t)y * img.w + img.w - 1]);
        }
    else
        for (int x = 0; x < img.w; x += 2) {
            add(img.px[x]);
            add(img.px[(size_t)(img.h - 1) * img.w + x]);
        }
    if (!n) return gfx::rgb(0x050505);
    img.edge[slot] = gfx::rgb((uint32_t)((sum[0] / n) << 16 | (sum[1] / n) << 8 | (sum[2] / n)));
    img.edge_known |= (uint8_t)(1 << slot);
    return img.edge[slot];
}
}

void draw_cover(Canvas& c, const Rect& r, const std::string& art, const std::string& title, int art_w, int shade,
                bool over_picture, const BoxStyle* stub, const std::string* homebrew_category) {
    const Theme& t = theme();
    const Style& st = style();
    const int ask_w = art_w > 0 ? art_w : r.w;
    const int ask_h = std::max(1, (int)lround((double)ask_w * r.h / std::max(1, r.w)));
    const gfx::Image* img = cover_image(art, ask_w, ask_h, gfx::Fit::Smart, true);
    if (!img && homebrew_category && !gfx::preview_get(art)) {
        draw_homebrew_stub(c, r, title, *homebrew_category, shade == 0 && !g_covers_passing);
        if (over_picture) return;
    } else if (!img) {
        if (over_picture) {
            c.fill_rounded(r, st.cover_radius, gfx::mix(t.surface_hi, t.text, 28));
            const int px = std::max(22, r.w / 9);
            const int line_h = std::max(1, gfx::font_metrics(Face::SansBold, px).line_height);
            const int lines = std::max(1, std::min(4, (r.h - r.h / 6 - r.h / 12) / line_h));
            gfx::draw_wrapped(c, Face::SansBold, px, r.x + r.w / 10, r.y + r.h / 6, r.w * 8 / 10, title, t.text, lines);
            return;
        }
        if (const gfx::Image* preview = gfx::preview_get(art)) {
            if (c.gpu()) c.flush();
            c.draw_image_in(*preview, r);
        } else {
            draw_generated_cover(c, r, title, stub, shade == 0);
        }
    } else {
        gfx::preview_note(art, *img);
        const float k = (float)r.w / ask_w;
        const int dw = (int)lroundf(img->lw() * k), dh = (int)lroundf(img->lh() * k);
        const bool fills = dw * 100 >= r.w * 96 && dh * 100 >= r.h * 96;
        if (fills) {
            if (!img->opaque) c.fill(r, gfx::rgb(0x050505));
            if (over_picture && img->lw() == r.w && img->lh() == r.h) c.draw_image_rounded(*img, r.x, r.y, st.cover_radius);
            else c.draw_image_in(*img, r);
            if (over_picture) return;
        } else {
            const Rect at{r.x + (r.w - dw) / 2, r.y + (r.h - dh) / 2, dw, dh};
            const Color band = gfx::mix(edge_colour(*img, dw < r.w), gfx::rgb(0x000000), 24);
            if (dw < r.w) {
                c.fill({r.x, r.y, at.x - r.x, r.h}, band);
                c.fill({at.right(), r.y, r.right() - at.right(), r.h}, band);
            } else {
                c.fill({r.x, r.y, r.w, at.y - r.y}, band);
                c.fill({r.x, at.bottom(), r.w, r.bottom() - at.bottom()}, band);
            }
            if (!img->opaque) c.fill(at, gfx::rgb(0x050505));
            c.draw_image_in(*img, at);
            if (over_picture) return;
        }
    }
    if (shade > 0)
        c.fill_vgradient({r.x, r.y + r.h * 55 / 100, r.w, r.h - r.h * 55 / 100}, gfx::with_alpha(gfx::rgb(0x000000), 0),
                         gfx::with_alpha(gfx::rgb(0x000000), shade));
    if (st.cover_radius > 0) {
        const int k = st.cover_radius / 2 + 2;
        const int cr = std::min(st.cover_radius, std::min(r.w, r.h) / 2);
        const int side = 2 * (st.cover_radius + k) + 2;
        if (c.gpu()) c.flush();
        const Color top = st.grid_backdrop ? t.bg : background_at(r.y / 32 * 32 + 8, c.height());
        const Color bottom = st.grid_backdrop ? t.bg : background_at(r.bottom() / 32 * 32 + 24, c.height());
        auto corner = [&](bool right, bool lower) {
            const int cx = right ? r.right() - cr : r.x, cy = lower ? r.bottom() - cr : r.y;
            const int rx = right ? r.right() + k - side : r.x - k, ry = lower ? r.bottom() + k - side : r.y - k;
            c.push_clip({cx, cy, cr, cr});
            c.stroke_rounded({rx, ry, side, side}, st.cover_radius + k, k, lower ? bottom : top);
            c.pop_clip();
            if (c.gpu()) c.flush();
        };
        corner(false, false);
        corner(true, false);
        corner(false, true);
        corner(true, true);
    }
}

void draw_focus_ring(Canvas& c, const Rect& r, int radius) {
    const Theme& t = theme();
    const Style& st = style();
    const int out = st.ring_gap + st.ring;
    c.stroke_rounded({r.x - out, r.y - out, r.w + 2 * out, r.h + 2 * out}, radius > 0 ? radius + out : 4, st.ring,
                     t.focus);
}

int draw_meta_line(Canvas& c, Face face, int px, int x, int y, int max_w, const std::vector<MetaPart>& parts) {
    const Theme& t = theme();
    static const std::string dot = "  \xC2\xB7  ";
    int cx = x;
    bool first = true, first_drawn = true;
    for (const MetaPart& p : parts) {
        if (p.text.empty()) continue;
        if (!first) {
            const int need = gfx::text_width(face, px, dot) + gfx::text_width(face, px, p.text);
            if (cx + need > x + max_w) break;
            cx += gfx::draw_text(c, face, px, cx, y, dot, t.faint);
        }
        first = false;
        const int room = x + max_w - cx;
        if (room <= 0 || (!first_drawn && gfx::text_width(face, px, p.text) > room)) break;
        cx += gfx::draw_text(c, face, px, cx, y, gfx::ellipsize(face, px, p.text, room), p.color ? p.color : t.muted);
        first_drawn = false;
    }
    return cx - x;
}

bool ListNav::update(const Input& in, int count, int visible, bool paging) {
    if (count <= 0) return false;
    const int before = index;
    if (in.repeat(kUp)) index = index > 0 ? index - 1 : (in.press(kUp) ? count - 1 : 0);
    if (in.repeat(kDown)) index = index < count - 1 ? index + 1 : (in.press(kDown) ? 0 : count - 1);
    if (paging && in.repeat(kLeft)) index = std::max(0, index - visible);
    if (paging && in.repeat(kRight)) index = std::min(count - 1, index + visible);
    clamp(count, visible);
    if (index != before) sound(Sfx::Move);
    return index != before;
}

void ListNav::clamp(int count, int visible) {
    index = std::max(0, std::min(index, count - 1));
    if (index < top) top = index;
    if (index >= top + visible) top = index - visible + 1;
    top = std::max(0, std::min(top, std::max(0, count - visible)));
}

bool GridNav::update(const Input& in, int count, int cols, int visible_rows) {
    if (count <= 0) return false;
    const int before = index;
    if (in.repeat(kLeft) && index % cols > 0) --index;
    if (in.repeat(kRight) && index % cols < cols - 1 && index + 1 < count) ++index;
    if (in.repeat(kUp) && index >= cols) index -= cols;
    if (in.repeat(kDown)) {
        if (index + cols < count) index += cols;
        else if (index / cols < (count - 1) / cols) index = count - 1;
    }
    if (in.repeat(kL2)) index = std::max(index % cols, index - cols * visible_rows);
    if (in.repeat(kR2)) index = std::min(count - 1, index + cols * visible_rows);
    clamp(count, cols, visible_rows);
    if (index != before) sound(Sfx::Move);
    return index != before;
}

void GridNav::clamp(int count, int cols, int visible_rows) {
    index = std::max(0, std::min(index, count - 1));
    const int row = index / cols;
    if (row < top_row) top_row = row;
    if (row >= top_row + visible_rows) top_row = row - visible_rows + 1;
    top_row = std::max(0, top_row);
}

}
