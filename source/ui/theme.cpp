#include "ui/theme.h"

#include <algorithm>

#include "core/i18n.h"
#include "gfx/font.h"

namespace ui {

using gfx::rgb;

namespace {
ThemeId g_theme = ThemeId::Modern;
int g_palette = 0;
int g_columns = kDefaultColumns;

struct Named { ThemeId id; const char* name; const char* label; };
const Named kThemes[] = {
    {ThemeId::Obsidian, "obsidian", N_("Obsidian")},
    {ThemeId::Ember, "ember", N_("Ember")},
    {ThemeId::Tide, "tide", N_("Tide")},
    {ThemeId::Modern, "modern", N_("Modern")},
    {ThemeId::Ps1, "ps1", N_("Retro Grey")},
    {ThemeId::Ps2, "ps2", N_("Black Tower")},
    {ThemeId::Ps3, "ps3", N_("Wave")},
    {ThemeId::Psp, "psp", N_("Handheld")},
    {ThemeId::Arcade, "arcade", N_("Retro arcade")},
};
constexpr int kThemeCount = sizeof kThemes / sizeof kThemes[0];
int theme_index(ThemeId id) {
    for (int i = 0; i < kThemeCount; ++i)
        if (kThemes[i].id == id) return i;
    return 0;
}

struct Palette {
    const char* name;
    Theme t;
    gfx::Color cta, cta_text;
};
#define C(x) rgb(0x##x)
#define T14(a, b, c, d, e, f, g, h, i, j, k, l, m, n) \
    Theme { C(a), C(b), C(c), C(d), C(e), C(f), C(g), C(h), C(i), C(j), C(k), C(l), C(m), C(n) }

const Palette kObsidian[] = {
    {N_("Graphite"), T14(0B0C0E, 0B0C0E, 17191D, 22252B, F2F3F5, A4A9B1, 6E737B, FFFFFF, 0B0C0E, 2A2D33, FFFFFF, FF5C5C, 3DD68C, FFB547),
     C(FFD43B), C(111111)},
    {N_("Midnight"), T14(080B12, 0C1220, 141B2A, 1E2738, F0F3F8, A0A8B8, 687088, FFFFFF, 080B12, 263048, FFFFFF, FF5C5C, 3DD68C, FFB547),
     C(4C8DFF), C(FFFFFF)},
    {N_("Ash"), T14(1C1D20, 26282C, 2C2E33, 383B41, F4F4F5, B4B7BD, 80848B, FFFFFF, 1C1D20, 3A3D43, FFFFFF, FF6B6B, 3DD68C, FFB547),
     C(3DD68C), C(0B1A12)},
};
const Palette kEmber[] = {
    {N_("Amber"), T14(0F0D0B, 17130F, 1C1814, 2A241D, F6F0E7, B5AB9C, 7A7166, FFB020, 1A1206, 3A3229, FFB020, FF6A5C, 7BD88F, FFC857),
     C(FFB020), C(1A1206)},
    {N_("Crimson"), T14(100A0A, 1A0F0F, 1E1414, 2C1D1D, F7EDED, B8A3A3, 7D6767, FF4D4D, 1A0606, 3A2626, FF6B6B, FF8A5C, 7BD88F, FFC857),
     C(FF4D4D), C(1A0606)},
    {N_("Copper"), T14(0E0C0A, 18130F, 1F1914, 2D251D, F5EEE6, B9AC9D, 7E7266, E08A4F, 1A0F06, 3A3027, E08A4F, FF6A5C, 7BD88F, FFC857),
     C(E08A4F), C(1A0F06)},
};
const Palette kTide[] = {
    {N_("Sea glass"), T14(0A1113, 0A1113, 132024, 1B2C31, E6EEF0, 97A7AC, 5E7076, 5ED6C4, 04201C, 1B2C31, 5ED6C4, FF6B6B, 5ED6C4, F2C14E),
     C(5ED6C4), C(04201C)},
    {N_("Lagoon"), T14(08101A, 0A1626, 112033, 1A2D45, E6EEF6, 95A8BC, 5C7088, 3FB8F0, 041826, 1A2D45, 3FB8F0, FF6B6B, 5ED6C4, F2C14E),
     C(3FB8F0), C(041826)},
    {N_("Moss"), T14(0C110B, 0E160D, 172215, 22301F, ECF2E8, A0AE98, 66745E, A3D65E, 142006, 22301F, A3D65E, FF6B6B, A3D65E, F2C14E),
     C(A3D65E), C(142006)},
};
const Palette kModern[] = {
    {N_("Navy"), T14(0A0F1C, 121A2E, 18223A, 24314F, E9EEF7, 9AA6BD, 5B6680, 2F7BFF, FFFFFF, 26314A, 6FA8FF, FF6B6B, 46C98B, F2C14E),
     C(2F7BFF), C(FFFFFF)},
    {N_("Ocean"), T14(06141C, 0B2230, 10293A, 183A50, E6F2F8, 94AEBD, 557080, 1FA3D9, FFFFFF, 1A3546, 6FD0FF, FF6B6B, 46C98B, F2C14E),
     C(1FA3D9), C(FFFFFF)},
    {N_("Forest"), T14(08130E, 0E2018, 132A1F, 1C3A2B, E8F3EC, 9DB5A6, 5C7366, 2FBF71, FFFFFF, 1C3326, 7FE0A8, FF6B6B, 46C98B, F2C14E),
     C(2FBF71), C(FFFFFF)},
};
const Palette kPs1[] = {
    {N_("Console grey"), T14(121214, 1E1E22, 2A2A2F, 3A3A40, EDEDED, ACACB2, 727278, C9C9CF, 121214, 34343A, D8D8DE, FF5C5C, 46C98B, F2C14E),
     C(E4312B), C(FFFFFF)},
    {N_("Boot screen"), T14(000000, 0A0A0A, 161616, 242424, F2F2F2, A8A8A8, 6C6C6C, F29D1F, 000000, 2A2A2A, F2F2F2, FF5C5C, 46C98B, F29D1F),
     C(F29D1F), C(000000)},
    {N_("Controller"), T14(101114, 1A1C21, 25282E, 33373F, ECEEF2, A9AEB8, 6F747E, 3E8EDE, FFFFFF, 30343C, 3E8EDE, E4312B, 2FB14A, F2C14E),
     C(2FB14A), C(FFFFFF)},
};
const Palette kPs2[] = {
    {N_("Deep blue"), T14(03050C, 0A1430, 0D1838, 162552, E4ECFF, 8FA2CC, 52648F, 3D7BFF, FFFFFF, 182650, 7FB0FF, FF6B6B, 46C98B, F2C14E),
     C(3D7BFF), C(FFFFFF)},
    {N_("Black"), T14(050505, 101014, 16161B, 222229, EEEEF2, A2A2AE, 666672, 4C6FFF, FFFFFF, 26262E, 9AB4FF, FF6B6B, 46C98B, F2C14E),
     C(4C6FFF), C(FFFFFF)},
    {N_("Crystal"), T14(050A10, 0E2030, 102536, 1A3850, E8F6FF, 98B8CC, 5A7A90, 66D9FF, 031018, 1A3850, A6ECFF, FF6B6B, 46C98B, F2C14E),
     C(66D9FF), C(031018)},
};
const Palette kPs3[] = {
    {N_("Blue"), T14(04101E, 1A4E8C, 0F2440, 1A3660, F2F6FC, A6B8D0, 6680A0, FFFFFF, 0A1A30, 1E3A5E, FFFFFF, FF6B6B, 46C98B, F2C14E),
     C(4FA3FF), C(FFFFFF)},
    {N_("Silver"), T14(0E1012, 5A6068, 222428, 33363C, F4F5F7, B8BCC2, 80858C, FFFFFF, 1A1C1F, 3A3D42, FFFFFF, FF6B6B, 46C98B, F2C14E),
     C(D0D4DA), C(111111)},
    {N_("Gold"), T14(120D04, 6E5016, 2A2010, 3C2E16, FBF4E4, CDBB94, 8F7D58, FFFFFF, 1A1206, 4A3A1C, FFE7A0, FF6B6B, 46C98B, F2C14E),
     C(F2C14E), C(1A1206)},
    {N_("Green"), T14(04120A, 245C30, 0F2A18, 183C24, EEF8F0, A4C4AC, 66866E, FFFFFF, 06140A, 1E4428, FFFFFF, FF6B6B, 5ED67A, F2C14E),
     C(5ED67A), C(06140A)},
    {N_("Red"), T14(14050A, 6A1624, 2A0E14, 3E1820, FBEEF0, CCA2AA, 8C6068, FFFFFF, 1A0609, 4A1E28, FFFFFF, FF8A8A, 46C98B, F2C14E),
     C(FF5A6E), C(FFFFFF)},
};
const Palette kPsp[] = {
    {N_("Glass blue"), T14(0A1218, 3A6E8C, 16303E, 22465A, F4FAFF, B0CAD8, 7392A4, FFFFFF, 0A1218, 2A4E62, BFE8FF, FF6B6B, 46C98B, F2C14E),
     C(8FD3FF), C(0A1218)},
    {N_("Glass orange"), T14(180F0A, 7C5034, 3E2616, 5A3822, FFF6F0, D8BCA8, A4846E, FFFFFF, 180F0A, 62402A, FFD8B8, FF6B6B, 46C98B, F2C14E),
     C(FFAA6E), C(180F0A)},
    {N_("Glass green"), T14(0A1410, 347C5A, 163E2C, 225A40, F0FFF6, A8D8BE, 6EA488, FFFFFF, 0A1410, 2A624A, BFFFE0, FF6B6B, 46C98B, F2C14E),
     C(6EFFB0), C(0A1410)},
};
const Palette kArcade[] = {
    {N_("Neon"), T14(000000, 0A0420, 0B0624, 24105C, FFFFFF, 00E5FF, 8A7BD0, FF2D95, FFFFFF, 00E5FF, FFE600, FF4040, 39FF14, FF9A00),
     C(FF2D95), C(FFFFFF)},
};
#undef T14
#undef C

struct Palettes { const Palette* list; int count; };
template <int N>
constexpr Palettes all(const Palette (&p)[N]) { return {p, N}; }
Palettes palettes_of(ThemeId id) {
    switch (id) {
    case ThemeId::Obsidian: return all(kObsidian);
    case ThemeId::Ember: return all(kEmber);
    case ThemeId::Tide: return all(kTide);
    case ThemeId::Ps1: return all(kPs1);
    case ThemeId::Ps2: return all(kPs2);
    case ThemeId::Ps3: return all(kPs3);
    case ThemeId::Psp: return all(kPsp);
    case ThemeId::Arcade: return all(kArcade);
    default: return all(kModern);
    }
}
const Palette& current_palette() {
    const Palettes p = palettes_of(g_theme);
    return p.list[g_palette >= 0 && g_palette < p.count ? g_palette : 0];
}

constexpr int kTvContentWidth = 1920 - 2 * 96;
void fit_columns(Style& st, int cols) {
    const GridFit fit = fit_grid(kTvContentWidth, cols);
    st.cols = fit.cols;
    st.box_w = fit.box_w;
    st.col_pitch = fit.col_pitch;
    st.row_pitch = fit.row_pitch;
}
}

GridFit fit_grid(int width, int cols) {
    const int gap = std::max(36, 260 / cols);
    GridFit f;
    f.cols = cols;
    f.box_w = (width - (cols - 1) * gap) / cols;
    f.col_pitch = f.box_w + gap;
    f.row_pitch = f.box_w + 92;
    return f;
}

void set_theme(ThemeId id) {
    g_theme = id;
    gfx::set_pixel_text(id == ThemeId::Arcade);
    gfx::set_square_corners(id == ThemeId::Arcade);
}
bool blink_on(uint64_t now_ms) { return (now_ms / 350) % 2 == 0; }
ThemeId theme_id() { return g_theme; }

ThemeId theme_from_name(const std::string& name) {
    for (const Named& t : kThemes)
        if (name == t.name) return t.id;
    return ThemeId::Modern;
}
const char* theme_name(ThemeId id) { return kThemes[theme_index(id)].name; }
const char* theme_label(ThemeId id) { return kThemes[theme_index(id)].label; }
ThemeId next_theme(ThemeId id, int step) {
    const int i = theme_index(id) + (step < 0 ? -1 : 1);
    return kThemes[(i + kThemeCount) % kThemeCount].id;
}

int palette_count(ThemeId id) { return palettes_of(id).count; }
const char* palette_label(ThemeId id, int index) {
    const Palettes p = palettes_of(id);
    return p.list[index >= 0 && index < p.count ? index : 0].name;
}
void set_palette(int index) { g_palette = index; }
int palette_index() { return g_palette; }

void set_grid_columns(int cols) { g_columns = std::max(kMinColumns, std::min(kMaxColumns, cols)); }
int grid_columns() { return g_columns; }

const Theme& theme() { return current_palette().t; }

const Style& style() {
    static const Style modern{false, StoreLayout::Grid, 5, 2, 304, 356, 396, 0.12f, 16, 4, 6,
                              true, true, true, 0, 0};
    static const Style obsidian{false, StoreLayout::Grid, 5, 2, 304, 356, 396, 0.12f, 16, 4, 6,
                                true, true, false, 0, 0};
    static const Style ember{false, StoreLayout::Grid, 5, 2, 304, 356, 396, 0.12f, 16, 4, 6,
                             true, true, true, 0, 0};
    static const Style tide{false, StoreLayout::Grid, 5, 2, 304, 356, 396, 0.12f, 16, 4, 6,
                            true, true, false, 0, 0};
    static const Style ps1{false, StoreLayout::Grid, 5, 2, 304, 356, 396, 0.10f, 0, 5, 5,
                           true, true, false, 0, 0};
    static const Style ps2{false, StoreLayout::Grid, 5, 2, 304, 356, 396, 0.12f, 6, 3, 6,
                           true, true, false, 0, 0};
    static const Style ps3{false, StoreLayout::Grid, 5, 2, 304, 356, 396, 0.12f, 12, 3, 6,
                           true, true, false, 0, 0};
    static const Style psp{false, StoreLayout::Grid, 5, 2, 304, 356, 396, 0.12f, 24, 3, 7,
                           true, true, false, 0, 0};
    static const Style arcade_style{false, StoreLayout::Grid, 5, 2, 304, 356, 396, 0.12f, 0, 4, 6,
                                    true, false, false, 0, 0};
    const Style* base = &modern;
    switch (g_theme) {
    case ThemeId::Obsidian: base = &obsidian; break;
    case ThemeId::Ember: base = &ember; break;
    case ThemeId::Tide: base = &tide; break;
    case ThemeId::Ps1: base = &ps1; break;
    case ThemeId::Ps2: base = &ps2; break;
    case ThemeId::Ps3: base = &ps3; break;
    case ThemeId::Psp: base = &psp; break;
    case ThemeId::Arcade: base = &arcade_style; break;
    default: break;
    }
    static Style current;
    static const Style* made_from = nullptr;
    static int made_cols = 0;
    static const Palette* made_palette = nullptr;
    const Palette& pal = current_palette();
    if (made_from != base || made_cols != g_columns || made_palette != &pal) {
        current = *base;
        if (current.layout == StoreLayout::Grid && !current.classic) fit_columns(current, g_columns);
        current.cases = false;
        current.cta = pal.cta;
        current.cta_text = pal.cta_text;
        made_from = base;
        made_cols = g_columns;
        made_palette = &pal;
    }
    return current;
}

}
