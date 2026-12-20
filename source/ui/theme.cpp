#include "ui/theme.h"

#include <algorithm>

#include "core/i18n.h"
#include "core/json.h"

namespace ui {

using gfx::rgb;

namespace {
ThemeId g_theme = ThemeId::Ps3;
int g_palette = 0;
int g_columns = kDefaultColumns;

struct Named { ThemeId id; const char* name; const char* label; };
const Named kThemes[] = {
    {ThemeId::Obsidian, "obsidian", N_("Obsidian")},
    {ThemeId::Ember, "ember", N_("Ember")},
    {ThemeId::Tide, "tide", N_("Tide")},
    {ThemeId::Ps1, "ps1", N_("Retro Grey")},
    {ThemeId::Ps2, "ps2", N_("Black Tower")},
    {ThemeId::Ps3, "ps3", N_("Wave")},
    {ThemeId::Psp, "psp", N_("Handheld")},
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
    {N_("Deep silver"), T14(07080A, 3C4148, 17191C, 272A2F, EEF0F3, A4A9B0, 6C7178, E3E6EA, 101114, 2B2E33, C9CDD3, FF6B6B, 46C98B, F2C14E),
     C(A9AFB7), C(0B0C0E)},
    {N_("Blue"), T14(04101E, 1A4E8C, 0F2440, 1A3660, F2F6FC, A6B8D0, 6680A0, FFFFFF, 0A1A30, 1E3A5E, FFFFFF, FF6B6B, 46C98B, F2C14E),
     C(4FA3FF), C(FFFFFF)},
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
#undef T14
#undef C

struct CustomColours {
    bool loaded = false;
    std::string name;
    std::vector<std::pair<int, gfx::Color>> theme;
    bool has_cta = false, has_cta_text = false;
    gfx::Color cta = 0, cta_text = 0;
    uint64_t generation = 0;
};
CustomColours g_custom;

struct ThemeKey { const char* key; gfx::Color Theme::*field; };
const ThemeKey kThemeKeys[] = {
    {"bg", &Theme::bg},           {"bg_top", &Theme::bg_top},   {"surface", &Theme::surface},
    {"surface_hi", &Theme::surface_hi}, {"text", &Theme::text}, {"muted", &Theme::muted},
    {"faint", &Theme::faint},     {"accent", &Theme::accent},   {"accent_text", &Theme::accent_text},
    {"divider", &Theme::divider}, {"focus", &Theme::focus},     {"error", &Theme::error},
    {"success", &Theme::success}, {"warning", &Theme::warning},
};
constexpr int kThemeKeyCount = sizeof kThemeKeys / sizeof kThemeKeys[0];

bool parse_colour(const std::string& text, gfx::Color& out) {
    const size_t start = !text.empty() && text[0] == '#' ? 1 : 0;
    if (text.size() - start != 6) return false;
    uint32_t v = 0;
    for (size_t i = start; i < text.size(); ++i) {
        const char ch = text[i];
        const int digit = ch >= '0' && ch <= '9' ? ch - '0' : ch >= 'a' && ch <= 'f' ? ch - 'a' + 10
                        : ch >= 'A' && ch <= 'F' ? ch - 'A' + 10 : -1;
        if (digit < 0) return false;
        v = v << 4 | (uint32_t)digit;
    }
    out = rgb(v);
    return true;
}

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
    case ThemeId::Psp: return all(kPsp);
    default: return all(kPs3);
    }
}
const Palette& custom_palette(const Palette& base) {
    static Palette built;
    static const Palette* built_from = nullptr;
    static uint64_t built_generation = ~0ull;
    if (built_from != &base || built_generation != g_custom.generation) {
        built = base;
        built.name = g_custom.name.empty() ? N_("Custom") : g_custom.name.c_str();
        for (const auto& colour : g_custom.theme) built.t.*kThemeKeys[colour.first].field = colour.second;
        if (g_custom.has_cta) built.cta = g_custom.cta;
        if (g_custom.has_cta_text) built.cta_text = g_custom.cta_text;
        built_from = &base;
        built_generation = g_custom.generation;
    }
    return built;
}

const Palette& current_palette() {
    const Palettes p = palettes_of(g_theme);
    if (g_custom.loaded && g_palette == p.count) return custom_palette(p.list[0]);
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

void set_theme(ThemeId id) { g_theme = id; }
ThemeId theme_id() { return g_theme; }

ThemeId theme_from_name(const std::string& name) {
    for (const Named& t : kThemes)
        if (name == t.name) return t.id;
    return ThemeId::Ps3;
}
const char* theme_name(ThemeId id) { return kThemes[theme_index(id)].name; }
const char* theme_label(ThemeId id) { return kThemes[theme_index(id)].label; }
ThemeId next_theme(ThemeId id, int step) {
    const int i = theme_index(id) + (step < 0 ? -1 : 1);
    return kThemes[(i + kThemeCount) % kThemeCount].id;
}

int palette_count(ThemeId id) { return palettes_of(id).count + (g_custom.loaded ? 1 : 0); }
const char* palette_label(ThemeId id, int index) {
    const Palettes p = palettes_of(id);
    if (g_custom.loaded && index == p.count) return g_custom.name.empty() ? N_("Custom") : g_custom.name.c_str();
    return p.list[index >= 0 && index < p.count ? index : 0].name;
}

bool is_custom_palette(ThemeId id, int index) { return g_custom.loaded && index == palettes_of(id).count; }
bool custom_colours_loaded() { return g_custom.loaded; }

void clear_custom_colours() {
    if (!g_custom.loaded) return;
    const uint64_t generation = g_custom.generation + 1;
    g_custom = CustomColours();
    g_custom.generation = generation;
}

int load_custom_colours(const std::string& json, std::vector<std::string>& problems) {
    bool ok = false;
    const lib::Json root = lib::Json::parse(json, &ok);
    if (!ok || !root.is_object()) {
        problems.push_back("not a JSON object");
        clear_custom_colours();
        return 0;
    }
    CustomColours next;
    next.generation = g_custom.generation + 1;
    for (const auto& member : root.members()) {
        const std::string& key = member.first;
        if (key == "name") {
            next.name = member.second.str().substr(0, 40);
            continue;
        }
        gfx::Color colour = 0;
        if (!parse_colour(member.second.str(), colour)) {
            problems.push_back(key + ": not a colour like \"#1A4E8C\"");
            continue;
        }
        if (key == "cta") {
            next.has_cta = true;
            next.cta = colour;
            continue;
        }
        if (key == "cta_text") {
            next.has_cta_text = true;
            next.cta_text = colour;
            continue;
        }
        int found = -1;
        for (int i = 0; i < kThemeKeyCount; ++i)
            if (key == kThemeKeys[i].key) found = i;
        if (found < 0) {
            problems.push_back(key + ": unknown colour name");
            continue;
        }
        next.theme.push_back({found, colour});
    }
    const int count = (int)next.theme.size() + next.has_cta + next.has_cta_text;
    next.loaded = count > 0;
    if (!next.loaded) problems.push_back("no colours");
    g_custom = std::move(next);
    return count;
}
void set_palette(int index) { g_palette = index; }
int palette_index() { return g_palette; }

void set_grid_columns(int cols) { g_columns = std::max(kMinColumns, std::min(kMaxColumns, cols)); }
int grid_columns() { return g_columns; }

const Theme& theme() { return current_palette().t; }

const Style& style() {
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
    const Style* base = &ps3;
    switch (g_theme) {
    case ThemeId::Obsidian: base = &obsidian; break;
    case ThemeId::Ember: base = &ember; break;
    case ThemeId::Tide: base = &tide; break;
    case ThemeId::Ps1: base = &ps1; break;
    case ThemeId::Ps2: base = &ps2; break;
    case ThemeId::Psp: base = &psp; break;
    default: break;
    }
    static Style current;
    static const Style* made_from = nullptr;
    static int made_cols = 0;
    static const Palette* made_palette = nullptr;
    static uint64_t made_generation = 0;
    const Palette& pal = current_palette();
    if (made_from != base || made_cols != g_columns || made_palette != &pal || made_generation != g_custom.generation) {
        current = *base;
        if (current.layout == StoreLayout::Grid && !current.classic) fit_columns(current, g_columns);
        current.cases = false;
        current.cta = pal.cta;
        current.cta_text = pal.cta_text;
        made_from = base;
        made_cols = g_columns;
        made_palette = &pal;
        made_generation = g_custom.generation;
    }
    return current;
}

}
