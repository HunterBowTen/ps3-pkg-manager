#include "ui/screens/common.h"
#include "ui/sound.h"

#include "core/i18n.h"
#include "core/log.h"
#include "pal/services.h"

namespace ui {
using namespace detail;

bool g_refreshing = false;

const char* const kSorts[] = {"name", N_("size"), N_("region"), "titleid", "critic", "user", N_("popularity"), "year"};
const char* const kSortNames[] = {N_("Name"), N_("Size"), N_("Region"), N_("Title ID"), N_("Critic score"), N_("User score"), N_("Popularity"),
                                  N_("Release year")};
std::string sort_name(const std::string& sort) {
    for (int i = 0; i < kSortCount; ++i)
        if (sort == kSorts[i]) return kSortNames[i];
    return N_("Name");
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
                         },
                         nullptr});
    }
    open_menu(ctx, N_("Language"), std::move(items));
}

void apply_appearance(const Context& ctx, const store::Config& cfg) {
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

int start_tab(const Context& ctx, const store::Config& cfg) {
    const auto names = tab_names(ctx);
    for (int i = 0; i < (int)names.size(); ++i)
        if (names[i] == cfg.start_tab) return i;
    return 0;
}

namespace {

void check_lists_in_background(const Context& ctx, const store::Config& cfg) {
    if (!cfg.populate_via_web || !cfg.auto_refresh_lists) return;
    const int64_t now = (int64_t)time(nullptr);
    if (cfg.lists_checked_at > 0 && cfg.lists_checked_at <= now && now - cfg.lists_checked_at < store::kListCheckSeconds)
        return;
    g_refreshing = true;
    lib::async<bool>(
        nullptr, [cfg, root = ctx.storage().data_root()]() { return store::Catalog::lists_changed(cfg, root); },
        [now, &ctx = ctx](bool& changed) {
            g_refreshing = false;
            if (auto cat = ctx.store.catalog()) {
                cat->config().lists_checked_at = now;
                cat->save_config();
            }
            LOG("catalog: launch check: %s", changed ? "a list changed, refreshing" : "lists unchanged");
            if (changed) reload_catalog(ctx, true, true);
        },
        2);
}

}

void apply_saved_settings(const Context& ctx) {
    auto saved = std::make_shared<store::Catalog>();
    saved->read_settings();
    ctx.store.set_catalog(saved);
    apply_appearance(ctx, saved->config());
    apply_sound(saved->config());
}

void reload_catalog(const Context& ctx, bool refresh, bool quiet) {
    if (g_loading || g_refreshing) return;
    (refresh ? g_refreshing : g_loading) = true;
    auto next = std::make_shared<store::Catalog>();
    lib::async<bool>(
        nullptr, [next, refresh]() { next->load(refresh); return true; },
        [next, refresh, quiet, &ctx = ctx](bool&) {
            g_loading = false;
            g_refreshing = false;
            if (refresh) {
                std::string note;
                for (const auto& line : next->refresh_notes()) note += (note.empty() ? "" : "\n") + line;
                LOG("catalog: refreshed: %s", note.c_str());
                if (quiet) {
                    if (!next->refresh_changed()) return;
                    std::string changed;
                    for (const auto& line : next->refresh_changes()) changed += (changed.empty() ? "" : "\n") + line;
                    ctx.app.toast(changed);
                } else {
                    ctx.app.toast(note.empty() ? std::string(T("No lists with a web address to refresh.")) : note);
                }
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
            if (!refresh) {
                int tab = start_tab(ctx, next->config());
                const auto names = tab_names(ctx);
                for (int i = 0; i < (int)names.size(); ++i)
                    if (!was_on.empty() && names[i] == was_on) tab = i;
                ctx.app.switch_tab(tab);
                check_lists_in_background(ctx, next->config());
            }
        },
        2);
}

void open_options_menu(const Context& ctx, store::Category category) {
    auto cat = ctx.store.catalog();
    std::vector<MenuItem> items;
    if (category == Category::Homebrew) {
        items.push_back({N_("Homebrew category"), [cat] { return cat->config().homebrew_category; }, [cat, &ctx = ctx] {
            std::vector<MenuItem> groups;
            for (const auto& group : store::homebrew_categories()) {
                int count = 0;
                for (const auto& item : cat->items(Category::Homebrew))
                    if (group == "All" || item.details().homebrew_category == group) ++count;
                if (group == "Other" && count == 0) continue;
                groups.push_back({group, [cat, group, count] {
                    return std::to_string(count) + (cat->config().homebrew_category == group ? " / " + std::string(T("Selected")) : "");
                }, [cat, group] {
                    cat->config().homebrew_category = group;
                    cat->save_config();
                }, nullptr});
            }
            open_menu(ctx, N_("Homebrew categories"), std::move(groups), N_("Choose the type of homebrew to browse."));
        }, nullptr});
    }
    auto changed = [cat] {
        cat->save_config();
    };
    items.push_back({N_("Refresh lists"), [] { return std::string(g_refreshing ? N_("Refreshing\xE2\x80\xA6") : ""); },
                     [&ctx = ctx] { reload_catalog(ctx, true); ctx.app.toast(N_("Refreshing the lists\xE2\x80\xA6")); }, nullptr});
    items.push_back({N_("Search"), [] { return g_search.empty() ? std::string(N_("Off")) : g_search; },
                     [&ctx = ctx] {
                         open_keyboard(ctx, N_("Search by name or title ID"), g_search, KeyboardKind::Text,
                                       [](const std::string& text) { g_search = lib::trim(text); });
                     },
                     nullptr});
    if (!g_search.empty())
        items.push_back({N_("Clear search"), nullptr, [] { g_search.clear(); }, nullptr});
    if (store::install_detectable(category)) {
        MenuItem installed{N_("Installed only"),
                           [cat] { return std::string(cat->config().only_installed ? N_("On") : N_("Off")); }, nullptr,
                           [cat, changed](int) {
                               cat->config().only_installed = !cat->config().only_installed;
                               changed();
                           }};
        installed.stay_open = true;
        items.push_back(installed);
    }
    items.push_back({N_("I'm feeling lucky"), [] { return Tn(kLuckyCount, "{1} random title", "{1} random titles", {std::to_string(kLuckyCount)}); },
                     [&ctx = ctx] {
                         g_lucky = (uint32_t)ctx.clock().now_ms() * 2654435761u | 1u;
                     },
                     nullptr});
    if (g_lucky) items.push_back({N_("Show all titles"), nullptr, [] { g_lucky = 0; }, nullptr});
    std::vector<int> sorts = {0, 1, 2, 3};
    if (has_scores(category)) sorts = {0, 1, 2, 3, 4, 5, 6, 7};
    else if (category == Category::Homebrew) sorts = {0, 1, 2, 3, 6, 7};
    MenuItem sort{N_("Sort by"),
                  [cat] {
                      for (int i = 0; i < 8; ++i)
                          if (cat->config().sort == kSorts[i]) return std::string(kSortNames[i]);
                      return std::string(N_("Name"));
                  },
                  nullptr,
                  [cat, changed, sorts](int dir) {
                      const int n = (int)sorts.size();
                      int i = 0;
                      for (int k = 0; k < n; ++k)
                          if (cat->config().sort == kSorts[sorts[k]]) i = k;
                      const bool was_score = store::score_sort(cat->config().sort) != store::ScoreSort::None;
                      cat->config().sort = kSorts[sorts[(i + dir + n) % n]];
                      const bool is_score = store::score_sort(cat->config().sort) != store::ScoreSort::None;
                      if (is_score != was_score) cat->config().ascending = !is_score;
                      cat->config().sort_chosen = true;
                      changed();
                  }};
    sort.stay_open = true;
    items.push_back(sort);
    MenuItem order{N_("Order"), [cat] { return std::string(cat->config().ascending ? N_("Ascending") : N_("Descending")); }, nullptr,
                   [cat, changed](int) {
                       cat->config().ascending = !cat->config().ascending;
                       cat->config().sort_chosen = true;
                       changed();
                   }};
    order.stay_open = true;
    items.push_back(order);
    for (const char* region : {N_("USA"), N_("Europe"), N_("Japan"), N_("Asia")}) {
        const std::string name = region;
        MenuItem r{Tf("Show {1}", {T(name)}),
                   [cat, name] {
                       const auto& rs = cat->config().regions;
                       return std::string(std::find(rs.begin(), rs.end(), name) != rs.end() ? N_("On") : N_("Off"));
                   },
                   nullptr,
                   [cat, name, changed](int) {
                       auto& rs = cat->config().regions;
                       auto found = std::find(rs.begin(), rs.end(), name);
                       if (found != rs.end()) rs.erase(found);
                       else rs.push_back(name);
                       cat->config().regions_chosen = true;
                       changed();
                   }};
        r.stay_open = true;
        items.push_back(r);
    }
    if (has_scores(category)) {
        static const int kMins[] = {0, 50, 60, 70, 80, 90};
        auto min_item = [cat, changed](const char* label, int store::ScoreFilter::*field) {
            MenuItem m{label,
                       [cat, field] {
                           const int v = cat->config().score_filter.*field;
                           return v ? std::to_string(v) + "+" : std::string(N_("Any"));
                       },
                       nullptr,
                       [cat, changed, field](int dir) {
                           int i = 0;
                           for (int k = 0; k < 6; ++k)
                               if (cat->config().score_filter.*field == kMins[k]) i = k;
                           cat->config().score_filter.*field = kMins[(i + dir + 6) % 6];
                           changed();
                       }};
            m.stay_open = true;
            return m;
        };
        items.push_back(min_item(N_("Min critic score"), &store::ScoreFilter::min_critic));
        items.push_back(min_item(N_("Min user score"), &store::ScoreFilter::min_user));
        MenuItem genre{N_("Genre"),
                       [cat] {
                           const int g = cat->config().score_filter.genre;
                           return g < 0 ? std::string(N_("Any")) : std::string(store::genre_label(g));
                       },
                       nullptr,
                       [cat, changed](int dir) {
                           int& g = cat->config().score_filter.genre;
                           g = (g + 1 + dir + store::kGenreCount + 1) % (store::kGenreCount + 1) - 1;
                           changed();
                       }};
        genre.stay_open = true;
        items.push_back(genre);
        auto toggle = [cat, changed](const char* label, bool store::ScoreFilter::*field, const char* on,
                                     const char* off) {
            MenuItem m{label,
                       [cat, field, on, off] { return std::string(cat->config().score_filter.*field ? on : off); },
                       nullptr,
                       [cat, changed, field](int) {
                           cat->config().score_filter.*field = !(cat->config().score_filter.*field);
                           changed();
                       }};
            m.stay_open = true;
            return m;
        };
        items.push_back(toggle(N_("Only titles with scores"), &store::ScoreFilter::only_rated, N_("On"), N_("Off")));
        items.push_back(toggle(N_("Demos"), &store::ScoreFilter::hide_demos, N_("Hidden"), N_("Shown")));
        MenuItem chips{N_("Scores on covers"), [cat] { return std::string(cat->config().score_chips ? N_("On") : N_("Off")); },
                       nullptr, [cat, changed](int) {
                           cat->config().score_chips = !cat->config().score_chips;
                           changed();
                       }};
        chips.stay_open = true;
        items.push_back(chips);
    }
    open_menu(ctx, N_("Sort & filter"), std::move(items), N_("Download, install and system options are in the Settings tab."));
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
