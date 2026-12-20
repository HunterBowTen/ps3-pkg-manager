#include "ui/screens/common.h"

#include <atomic>
#include "ui/sound.h"

#include "core/i18n.h"
#include "core/log.h"
#include "gfx/font.h"
#include "pal/services.h"

namespace ui {
using namespace detail;

bool g_refreshing = false;
bool g_lists_refreshed = false;

namespace {

struct SortChoice {
    const char* sort;
    bool ascending;
    const char* label;
};
const SortChoice kSortChoices[] = {
    {"popularity", false, N_("Most popular")},  {"critic", false, N_("Highest critic score")},
    {"user", false, N_("Highest user score")},  {"year", false, N_("Newest")},
    {"year", true, N_("Oldest")},               {"name", true, N_("Name A\xE2\x80\x93Z")},
    {"name", false, N_("Name Z\xE2\x80\x93" "A")}, {"size", false, N_("Largest")},
    {"size", true, N_("Smallest")},             {"region", true, N_("Region")},
    {"titleid", true, N_("Title ID")},
};
constexpr int kSortChoiceCount = (int)(sizeof kSortChoices / sizeof kSortChoices[0]);
constexpr int kNameAtoZ = 5;

}

std::vector<int> sort_choices() {
    std::vector<int> all;
    for (int i = 0; i < kSortChoiceCount; ++i) all.push_back(i);
    return all;
}

std::vector<int> sort_choices(Category c) {
    std::vector<int> out;
    for (int i = 0; i < kSortChoiceCount; ++i) {
        const store::ScoreSort by = store::score_sort(kSortChoices[i].sort);
        const bool homebrew_ok = by == store::ScoreSort::Popularity || by == store::ScoreSort::Year;
        if (by == store::ScoreSort::None || has_scores(c) || (c == Category::Homebrew && homebrew_ok)) out.push_back(i);
    }
    return out;
}

int sort_choice(const store::Config& cfg, const std::vector<int>& choices) {
    for (int i : choices)
        if (cfg.sort == kSortChoices[i].sort && cfg.ascending == kSortChoices[i].ascending) return i;
    for (int i : choices)
        if (cfg.sort == kSortChoices[i].sort) return i;
    return kNameAtoZ;
}

const char* sort_choice_label(int choice) {
    return choice >= 0 && choice < kSortChoiceCount ? kSortChoices[choice].label : kSortChoices[kNameAtoZ].label;
}

void set_sort_choice(store::Config& cfg, int choice) {
    if (choice < 0 || choice >= kSortChoiceCount) return;
    cfg.sort = kSortChoices[choice].sort;
    cfg.ascending = kSortChoices[choice].ascending;
    cfg.sort_chosen = true;
}

void open_sort_menu(const Context& ctx, std::vector<int> choices) {
    auto cat = ctx.store.catalog();
    std::vector<MenuItem> items;
    int focus = 0;
    for (int choice : choices) {
        if (choice == sort_choice(cat->config(), choices)) focus = (int)items.size();
        items.push_back({kSortChoices[choice].label,
                         [cat, choice, choices] {
                             return std::string(sort_choice(cat->config(), choices) == choice ? "\xE2\x80\xA2" : "");
                         },
                         [cat, choice] {
                             set_sort_choice(cat->config(), choice);
                             cat->save_config();
                         },
                         nullptr});
    }
    open_menu(ctx, N_("Sort by"), std::move(items), "", focus);
}

std::string regions_text(const store::Config& cfg) {
    std::string text;
    for (const char* r : {N_("Europe"), N_("USA"), N_("Japan"), N_("Asia")})
        if (std::find(cfg.regions.begin(), cfg.regions.end(), r) != cfg.regions.end())
            text += (text.empty() ? "" : ", ") + std::string(T(r));
    return text.empty() ? std::string(T("None")) : text;
}
void open_regions_menu(const Context& ctx) {
    auto cat = ctx.store.catalog();
    std::vector<MenuItem> items;
    for (const char* region : {N_("Europe"), N_("USA"), N_("Japan"), N_("Asia")}) {
        const std::string name = region;
        MenuItem r{name,
                   [cat, name] {
                       const auto& rs = cat->config().regions;
                       return std::string(std::find(rs.begin(), rs.end(), name) != rs.end() ? N_("On") : N_("Off"));
                   },
                   [cat, name] {
                       auto& rs = cat->config().regions;
                       auto found = std::find(rs.begin(), rs.end(), name);
                       if (found != rs.end()) rs.erase(found);
                       else rs.push_back(name);
                       cat->config().regions_chosen = true;
                       cat->save_config();
                   },
                   nullptr};
        r.stay_open = true;
        items.push_back(r);
    }
    open_menu(ctx, N_("Regions"), std::move(items), N_("Titles from the regions turned on are shown."));
}

std::string language_name(const std::string& code) {
    size_t count = 0;
    const lib::Language* all = lib::languages(count);
    for (size_t i = 0; i < count; ++i)
        if (code == all[i].code) return all[i].name;
    return all[0].name;
}
void open_language_menu(const Context& ctx) {
    auto cat = ctx.store.catalog();
    size_t count = 0;
    const lib::Language* all = lib::languages(count);
    std::vector<MenuItem> items;
    for (size_t i = 0; i < count; ++i) {
        const std::string code = all[i].code;
        items.push_back({all[i].name,
                         [cat, code] { return std::string(cat->config().language == code ? "\xE2\x80\xA2" : ""); },
                         [cat, code, &ctx = ctx] {
                             cat->config().language = code;
                             apply_appearance(ctx, cat->config());
                             cat->save_config();
                             lib::run_async([code] { gfx::fonts_preload_system(code); }, 0);
                         },
                         nullptr});
    }
    open_menu(ctx, N_("Language"), std::move(items));
}

void read_custom_colours(const Context& ctx) {
    static std::string last;
    static bool read_before = false;
    std::string text;
    const bool found = lib::read_file(lib::join_path(ctx.storage().data_root(), kCustomColoursFile), text, 64 * 1024);
    if (read_before && text == last) return;
    read_before = true;
    last = text;
    if (!found) {
        clear_custom_colours();
        return;
    }
    std::vector<std::string> problems;
    const int count = load_custom_colours(text, problems);
    LOG("theme: %s: %d colours%s", kCustomColoursFile, count, problems.empty() ? "" : ", with problems:");
    for (const std::string& problem : problems) LOG("theme: %s: %s", kCustomColoursFile, problem.c_str());
}

void apply_appearance(const Context& ctx, const store::Config& cfg) {
    read_custom_colours(ctx);
    const ThemeId id = theme_from_name(cfg.theme);
    set_theme(id);
    const auto pal = cfg.palettes.find(theme_name(id));
    set_palette(pal == cfg.palettes.end() ? 0 : pal->second);
    set_grid_columns(cfg.grid_columns);
    const uint64_t started = ctx.clock().now_us();
    set_language(cfg.language);
    LOG("language: %s in %llu us", cfg.language.empty() ? "en" : cfg.language.c_str(),
        (unsigned long long)(ctx.clock().now_us() - started));
}

const std::vector<AppIcon>& app_icons() {
    static const std::vector<AppIcon> all{{"gamepad-box", N_("Gamepad box")}, {"gear", N_("Gear")}, {"box", N_("Box")}};
    return all;
}

namespace {
const char kColour[] = "-colour";
}

bool app_icon_in_colour(const std::string& key) { return lib::ends_with(key, kColour); }

int app_icon_index(const std::string& key) {
    const std::string shape = app_icon_in_colour(key) ? key.substr(0, key.size() - strlen(kColour)) : key;
    for (int i = 0; i < (int)app_icons().size(); ++i)
        if (shape == app_icons()[i].key) return i;
    return 0;
}

std::string app_icon_key(int index, bool colour) {
    const int n = (int)app_icons().size();
    return std::string(app_icons()[((index % n) + n) % n].key) + (colour ? kColour : "");
}

bool read_app_icon(const Context& ctx, const std::string& key, std::string& png) {
    const std::string name = app_icon_key(app_icon_index(key), app_icon_in_colour(key));
    const std::string root = ctx.storage().assets_root();
    const std::string file = "icons/" + name + ".png";
    if (lib::read_file(lib::join_path(root, file), png, 1 << 20) && !png.empty()) return true;
    const std::string source = name == "gamepad-box" ? "ps3/ICON0.PNG" : "ps3/" + file;
    return lib::read_file(lib::join_path(root, source), png, 1 << 20) && !png.empty();
}

bool apply_app_icon(const Context& ctx, const std::string& key, std::string& problem) {
    std::string png;
    if (!read_app_icon(ctx, key, png)) {
        problem = N_("Could not change the app icon.");
        LOG("app icon: cannot read %s", key.c_str());
        return false;
    }
    return ctx.content.set_app_icon(png, problem);
}

int start_tab(const Context& ctx, const store::Config& cfg) {
    const auto names = tab_names(ctx);
    for (int i = 0; i < (int)names.size(); ++i)
        if (names[i] == cfg.start_tab) return i;
    return 0;
}

namespace {

std::shared_ptr<std::atomic<int>> g_lists_done = std::make_shared<std::atomic<int>>(0);

class RefreshScreen : public Screen {
public:
    explicit RefreshScreen(const Context& context) : Screen(context), list_started_(context.clock().now_ms()), started_(list_started_) {}

    bool overlay() const override { return true; }
    bool keep_on_root_change() const override { return true; }
    bool animating() const override { return true; }

    void update(const Input&) override {
        const uint64_t now = ctx.clock().now_ms();
        const int total = (int)store::Category::Count;
        const int done = std::min(g_lists_done->load(), total);
        if (done != last_done_) {
            last_done_ = done;
            list_started_ = now;
        }
        float target = 1.0f;
        if (g_refreshing) {
            const float within = 0.9f * (1.0f - expf(-(float)(now - list_started_) / kCreepMs));
            const float by_lists = ((float)done + within) / (float)(total + 1);
            const float by_time = 0.9f * (1.0f - expf(-(float)(now - started_) / kWholeMs));
            target = std::max(by_lists, by_time);
        }
        const float step = g_refreshing ? 0.08f : 0.2f;
        shown_ = std::max(shown_, shown_ + (target - shown_) * step);
        if (!g_refreshing && target - shown_ < 0.002f) shown_ = 1.0f;
        if (shown_ < 1.0f) return;
        if (!done_at_) done_at_ = now;
        else if (now - done_at_ >= kShowDoneMs) ctx.app.pop();
    }

    void draw(gfx::Canvas& c) override {
        const Theme& t = theme();
        const Metrics& m = ctx.metrics;
        c.fill({0, 0, c.width(), c.height()}, gfx::with_alpha(gfx::rgb(0x05070B), 210));
        const int head_line = gfx::font_metrics(Face::SansBold, m.head_px).line_height;
        const int body_line = gfx::font_metrics(Face::Sans, m.body_px).line_height;
        const int w = std::min(c.width() - 2 * m.edge_x, 720), pad = 40;
        const int h = pad + head_line + 28 + 12 + 20 + body_line + pad;
        const Rect panel{(c.width() - w) / 2, (c.height() - h) / 2, w, h};
        c.fill_rounded(panel, 18, t.surface);
        const int x = panel.x + pad, inner = w - 2 * pad;
        int y = panel.y + pad;
        draw_ticker(c, Face::SansBold, m.head_px, x, y, inner, T("Refreshing the lists\xE2\x80\xA6"), t.text, true);
        y += head_line + 28;
        const bool finished = shown_ >= 1.0f;
        const int percent = std::min(100, (int)(shown_ * 100.0f));
        draw_progress(c, {x, y, inner, 12}, shown_);
        y += 12 + 20;
        gfx::draw_text(c, Face::Sans, m.body_px, x, y, finished ? std::string(T("Done")) : std::to_string(percent) + "%",
                       finished ? t.accent : t.muted);
    }

private:
    static constexpr uint64_t kShowDoneMs = 1200;
    static constexpr float kCreepMs = 6000.0f;
    static constexpr float kWholeMs = 15000.0f;
    uint64_t list_started_ = 0, started_ = 0, done_at_ = 0;
    int last_done_ = 0;
    float shown_ = 0.0f;
};

}

void refresh_lists(const Context& ctx) {
    if (g_loading || g_refreshing || g_lists_refreshed) return;
    ctx.app.push(std::make_unique<RefreshScreen>(ctx));
    reload_catalog(ctx, true);
}

void apply_saved_settings(const Context& ctx) {
    auto saved = std::make_shared<store::Catalog>();
    saved->read_settings();
    ctx.store.set_catalog(saved);
    apply_appearance(ctx, saved->config());
    apply_sound(saved->config());
    std::string problem;
    if (ctx.content.caps().app_icon && !apply_app_icon(ctx, saved->config().app_icon, problem))
        LOG("app icon: %s", problem.c_str());
}

void reload_catalog(const Context& ctx, bool refresh) {
    constexpr uint64_t kRoomForSecondCatalog = 48ull * 1024 * 1024;
    if (g_loading || g_refreshing) return;
    (refresh ? g_refreshing : g_loading) = true;
    bool put_away = false;
    std::string put_away_tab;
    if (const auto current = ctx.store.catalog();
        current && current->loaded() && ctx.memory().free_bytes() < current->memory_bytes() + kRoomForSecondCatalog) {
        const auto names = tab_names(ctx);
        const int tab = ctx.app.root_tab();
        if (tab >= 0 && tab < (int)names.size()) put_away_tab = names[tab];
        put_away = true;
        LOG("catalog: no room for a second catalog of %zu KB (%s); the current lists are put away while the new ones load",
            current->memory_bytes() / 1024, ctx.system().memory_report().c_str());
        auto waiting = std::make_shared<store::Catalog>();
        waiting->read_settings();
        ctx.store.set_catalog(waiting);
    }
    auto next = std::make_shared<store::Catalog>();
    if (refresh) {
        g_lists_done->store(0);
        next->report_progress(g_lists_done);
    }
    lib::async<bool>(
        nullptr, [next, refresh]() { next->load(refresh); return true; },
        [next, refresh, put_away, put_away_tab, &ctx = ctx](bool&) {
            g_loading = false;
            g_refreshing = false;
            if (refresh) g_lists_refreshed = true;
            if (next->out_of_memory() && ctx.store.catalog() && ctx.store.catalog()->loaded()) {
                LOG("catalog: not enough memory for the new lists; the current ones stay");
                ctx.app.toast(T("Not enough memory to update the lists. The current lists stay."));
                return;
            }
            if (refresh) {
                std::string note;
                for (const auto& line : next->refresh_notes()) note += (note.empty() ? "" : "\n") + line;
                LOG("catalog: refreshed: %s", note.c_str());
            }
            std::string was_on;
            if (ctx.store.catalog() && ctx.store.catalog()->loaded()) {
                const auto names = tab_names(ctx);
                const int tab = ctx.app.root_tab();
                if (tab >= 0 && tab < (int)names.size()) was_on = names[tab];
            }
            ctx.store.set_catalog(next);
            lib::log_set_debug(next->config().debug_log);
            apply_appearance(ctx, next->config());
            apply_sound(next->config());
            store::refresh_installed();
            forget_file_states();
            ctx.store.downloads().start();
            LOG("catalog: %zu titles", next->total());
            for (const auto& p : next->problems()) LOG("catalog: %s", p.c_str());
            if (next->out_of_memory() || next->titles_left_out())
                ctx.app.toast(T("Some lists were left out: not enough memory."));
            if (put_away) {
                const auto names = tab_names(ctx);
                for (int i = 0; i < (int)names.size(); ++i)
                    if (names[i] == put_away_tab) ctx.app.switch_tab(i);
            }
            if (!refresh) {
                int tab = start_tab(ctx, next->config());
                const auto names = tab_names(ctx);
                for (int i = 0; i < (int)names.size(); ++i)
                    if (!was_on.empty() && names[i] == was_on) tab = i;
                ctx.app.switch_tab(tab);
            }
        },
        2);
}

namespace {

const char* installed_filter_label(store::InstalledFilter f) {
    switch (f) {
        case store::InstalledFilter::Installed: return N_("Installed");
        case store::InstalledFilter::NotInstalled: return N_("Not installed");
        default: return N_("Any");
    }
}

}

int active_filters(const store::Config& cfg, Category c) {
    int n = 0;
    if (c == Category::Homebrew && cfg.homebrew_category != "All") ++n;
    if (has_scores(c)) {
        const store::ScoreFilter& f = cfg.score_filter;
        n += f.genre >= 0;
        n += f.min_score > 0 || f.only_rated;
    }
    n += cfg.installed_filter != store::InstalledFilter::Any && store::install_detectable(c);
    return n;
}

std::vector<std::string> active_filter_labels(const store::Config& cfg, Category c) {
    std::vector<std::string> labels;
    if (has_scores(c)) {
        const store::ScoreFilter& f = cfg.score_filter;
        if (f.genre >= 0) labels.push_back(T(store::genre_label(f.genre)));
        if (f.min_score > 0) labels.push_back(std::to_string(f.min_score) + "+");
        else if (f.only_rated) labels.push_back(T("Has a score"));
    }
    if (store::install_detectable(c) && cfg.installed_filter != store::InstalledFilter::Any)
        labels.push_back(T(installed_filter_label(cfg.installed_filter)));
    return labels;
}

namespace {

void clear_filters(store::Config& cfg, Category c) {
    if (c == Category::Homebrew) cfg.homebrew_category = "All";
    if (has_scores(c)) {
        store::ScoreFilter& f = cfg.score_filter;
        f.genre = -1;
        f.min_score = 0;
        f.only_rated = false;
    }
    if (store::install_detectable(c)) cfg.installed_filter = store::InstalledFilter::Any;
}

// The Score row's steps: any title, titles with a score, then a minimum score.
const int kScoreSteps[] = {0, -1, 50, 60, 70, 80, 90};
constexpr int kScoreStepCount = (int)(sizeof kScoreSteps / sizeof kScoreSteps[0]);

int score_step(const store::ScoreFilter& f) { return f.min_score > 0 ? f.min_score : f.only_rated ? -1 : 0; }

void open_genre_menu(const Context& ctx) {
    auto cat = ctx.store.catalog();
    std::vector<MenuItem> items;
    for (int g = -1; g < store::kGenreCount; ++g)
        items.push_back({g < 0 ? std::string(N_("Any")) : std::string(store::genre_label(g)),
                         [cat, g] { return std::string(cat->config().score_filter.genre == g ? "\xE2\x80\xA2" : ""); },
                         [cat, g] {
                             cat->config().score_filter.genre = g;
                             cat->save_config();
                         },
                         nullptr});
    open_menu(ctx, N_("Genre"), std::move(items), "", cat->config().score_filter.genre + 1);
}

void open_homebrew_category_menu(const Context& ctx) {
    auto cat = ctx.store.catalog();
    std::vector<MenuItem> groups;
    int focus = 0;
    for (const auto& group : store::homebrew_categories()) {
        int count = 0;
        for (const auto& item : cat->items(Category::Homebrew))
            if (group == "All" || item.details().homebrew_category == group) ++count;
        if (group == "Other" && count == 0) continue;
        if (cat->config().homebrew_category == group) focus = (int)groups.size();
        groups.push_back({group, [cat, group, count] {
            return std::to_string(count) + (cat->config().homebrew_category == group ? "  \xE2\x80\xA2" : "");
        }, [cat, group] {
            cat->config().homebrew_category = group;
            cat->save_config();
        }, nullptr});
    }
    open_menu(ctx, N_("Homebrew categories"), std::move(groups), N_("Choose the type of homebrew to browse."), focus);
}


}

void open_options_menu(const Context& ctx, store::Category category) {
    auto cat = ctx.store.catalog();
    std::vector<MenuItem> items;
    items.push_back(menu_heading(N_("Sort")));
    const auto choices = sort_choices(category);
    MenuItem sort{N_("Sort by"), [cat, choices] { return std::string(sort_choice_label(sort_choice(cat->config(), choices))); },
                  [&ctx = ctx, choices] { open_sort_menu(ctx, choices); }, nullptr};
    sort.adjust = [cat, choices](int dir) {
        const int n = (int)choices.size();
        const int now = sort_choice(cat->config(), choices);
        int at = 0;
        for (int k = 0; k < n; ++k)
            if (choices[k] == now) at = k;
        set_sort_choice(cat->config(), choices[(at + dir + n) % n]);
        cat->save_config();
    };
    sort.stay_open = sort.submenu = true;
    items.push_back(sort);

    items.push_back(menu_heading(N_("Filter")));
    if (category == Category::Homebrew) {
        MenuItem group{N_("Homebrew category"), [cat] { return cat->config().homebrew_category; },
                       [&ctx = ctx] { open_homebrew_category_menu(ctx); }, nullptr};
        group.stay_open = group.submenu = true;
        items.push_back(group);
    }
    MenuItem regions{N_("Regions"), [cat] { return regions_text(cat->config()); }, [&ctx = ctx] { open_regions_menu(ctx); },
                     nullptr};
    regions.stay_open = true;
    items.push_back(regions);
    if (has_scores(category)) {
        MenuItem genre{N_("Genre"),
                       [cat] {
                           const int g = cat->config().score_filter.genre;
                           return g < 0 ? std::string(N_("Any")) : std::string(store::genre_label(g));
                       },
                       [&ctx = ctx] { open_genre_menu(ctx); }, nullptr};
        genre.adjust = [cat](int dir) {
            const int n = store::kGenreCount + 1;
            int& g = cat->config().score_filter.genre;
            g = (g + 1 + dir + n) % n - 1;
            cat->save_config();
        };
        genre.stay_open = genre.submenu = true;
        items.push_back(genre);
        MenuItem score{N_("Score"),
                       [cat] {
                           const int v = score_step(cat->config().score_filter);
                           return v > 0 ? std::to_string(v) + "+" : std::string(v < 0 ? N_("Has a score") : N_("Any"));
                       },
                       nullptr,
                       [cat](int dir) {
                           store::ScoreFilter& f = cat->config().score_filter;
                           int i = 0;
                           for (int k = 0; k < kScoreStepCount; ++k)
                               if (score_step(f) == kScoreSteps[k]) i = k;
                           const int next = kScoreSteps[(i + dir + kScoreStepCount) % kScoreStepCount];
                           f.min_score = std::max(0, next);
                           f.only_rated = next < 0;
                           cat->save_config();
                       }};
        score.stay_open = true;
        items.push_back(score);
    }
    if (store::install_detectable(category)) {
        MenuItem installed{N_("Install status"), [cat] { return std::string(installed_filter_label(cat->config().installed_filter)); },
                           nullptr, [cat](int dir) {
                               auto& f = cat->config().installed_filter;
                               f = (store::InstalledFilter)(((int)f + dir + 3) % 3);
                               cat->save_config();
                           }};
        installed.stay_open = true;
        items.push_back(installed);
    }
    MenuItem clear{N_("Clear filters"), [cat, category] { return std::to_string(active_filters(cat->config(), category)); },
                   [cat, category] {
                       clear_filters(cat->config(), category);
                       cat->save_config();
                   },
                   nullptr};
    clear.stay_open = true;
    clear.shown = [cat, category] { return active_filters(cat->config(), category) > 0; };
    items.push_back(clear);

    items.push_back(menu_heading(N_("Content")));
    MenuItem update{N_("Update lists now"), nullptr, [&ctx = ctx] { refresh_lists(ctx); }, nullptr};
    update.disabled = [] { return g_lists_refreshed; };
    items.push_back(update);
    open_menu(ctx, N_("Sort & filter"), std::move(items));
}

std::string download_location_name(const std::string& path) { return store::destination_label(path); }
void choose_usb_drive(const Context& ctx, std::function<void()> selected) {
    auto cat = ctx.store.catalog();
    auto& cfg = cat->config();
    const auto drives = store::connected_usb_drives();
    const auto use = [cat, selected, &ctx = ctx](const std::string& path) {
        cat->config().download_to_usb = true;
        cat->config().download_path = path;
        cat->save_config();
        ctx.app.toast(Tf("Downloads will be saved to: {1}", {download_location_name(path)}));
        if (selected) selected();
    };
    if (drives.size() == 1) { use(drives.front()); return; }
    if (drives.empty()) {
        cfg.download_to_usb = true;
        cfg.download_path.clear();
        cat->save_config();
        ctx.app.toast(N_("USB selected. Connect a USB drive before downloading."));
        return;
    }
    std::vector<MenuItem> items;
    for (const auto& drive : drives)
        items.push_back({download_location_name(drive), nullptr, [use, drive, &ctx = ctx] {
                             const auto now = store::connected_usb_drives();
                             if (std::find(now.begin(), now.end(), drive) == now.end()) {
                                 ctx.app.toast(Tf("{1} is not connected", {download_location_name(drive)}));
                                 return;
                             }
                             use(drive);
                         }, nullptr});
    open_menu(ctx, N_("Choose a USB drive"), std::move(items), N_("More than one USB drive is connected."));
}

void open_download_location_menu(const Context& ctx) {
    auto cat = ctx.store.catalog();
    std::vector<MenuItem> items;
    items.push_back({"Console", [cat] { return cat->config().download_to_usb ? "" : N_("In use"); }, [cat, &ctx = ctx] {
        cat->config().download_to_usb = false;
        cat->config().download_path = store::console_download_path();
        cat->save_config();
        ctx.app.toast(Tf("Downloads will be saved to: {1}", {T("Console")}));
    }, nullptr});
    items.push_back({N_("USB drive"), [cat] { return cat->config().download_to_usb ? N_("In use") : ""; },
        [&ctx = ctx] { choose_usb_drive(ctx, nullptr); }, nullptr});
    open_menu(ctx, N_("Download destination"), std::move(items),
        N_("One USB drive is selected automatically; choose a drive when several are connected."));
}

}
