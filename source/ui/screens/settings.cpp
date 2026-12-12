#include "ui/screens/common.h"
#include "ui/sound.h"
#include "core/i18n.h"
#include "net/url.h"
#include "store/endpoints.h"

namespace ui {
using namespace detail;

void import_sources_from_usb(const Context& ctx) {
    auto cat = ctx.store.catalog();
    for (const auto& drive : store::connected_usb_drives()) {
        const std::string path = lib::join_path(drive, store::kSourcesFile);
        std::string text, problem;
        if (!lib::read_file(path, text, 256 * 1024)) continue;
        const int set = store::import_content_urls(text, cat->config(), problem);
        if (set <= 0) {
            LOG("catalog: %s: %s", path.c_str(), problem.c_str());
            ctx.app.toast(Tf("{1}: {2}", {store::kSourcesFile, T(problem)}));
            return;
        }
        LOG("catalog: %d list addresses imported from %s", set, path.c_str());
        cat->save_config();
        ctx.app.toast(Tf("{1} list addresses imported from {2}.", {std::to_string(set), download_location_name(drive)}));
        reload_catalog(ctx);
        return;
    }
    ctx.app.toast(Tf("No {1} at the root of a USB drive.", {store::kSourcesFile}));
}

void edit_source_url(const Context& ctx, std::shared_ptr<store::Catalog> cat, int i, const std::string& start) {
    const auto category = (Category)i;
    open_keyboard(ctx, Tf("{1} content list URL (empty: local files)", {T(store::category_name(category))}), start,
        KeyboardKind::Url, [cat, i, &ctx = ctx](const std::string& value) {
            const std::string url = lib::trim(value);
            if (!url.empty() && !lib::is_web_url(url)) {
                ctx.app.toast(N_("Enter an http:// or https:// URL."));
                edit_source_url(ctx, cat, i, value);
                return;
            }
            cat->config().content_urls[i] = url;
            if (!url.empty()) cat->config().populate_via_web = true;
            cat->save_config();
            reload_catalog(ctx);
        });
}

void open_content_sources(const Context& ctx) {
    auto cat = ctx.store.catalog();
    std::vector<MenuItem> items;
    items.push_back({N_("Import from USB"), nullptr, [&ctx = ctx] { import_sources_from_usb(ctx); }, nullptr});
    for (int i = 0; i < (int)Category::Count; ++i) {
        const auto category = (Category)i;
        items.push_back({store::category_name(category),
            [cat, i] {
                const std::string& url = cat->config().content_urls[i];
                return url.empty() ? N_("Local files")
                       : url == store::endpoints::kHomebrewCatalog ? N_("Built-in catalog") : N_("Web source");
            },
            [cat, i, &ctx = ctx] { edit_source_url(ctx, cat, i, cat->config().content_urls[i]); }, nullptr, true});
    }
    items.push_back({N_("Use the built-in homebrew catalog"), nullptr, [cat, &ctx = ctx] {
                         cat->config().content_urls[(int)Category::Homebrew] = store::endpoints::kHomebrewCatalog;
                         cat->config().populate_via_web = true;
                         cat->save_config();
                         reload_catalog(ctx);
                     }, nullptr});
    open_menu(ctx, N_("Content sources"), std::move(items),
              N_("Use your own content lists. The Homebrew tab starts with the built-in homebrew catalog: apps from "
                 "their authors' own GitHub releases, checked against SHA-256 checksums."));
}

constexpr uint64_t kCacheBytesPerTitle = 15 * 1024, kCacheBackgroundBytes = 17 * 1024;
constexpr double kCacheSecondsPerTitle = 4.5 / store::prefetch::kParallel, kCacheBackgroundSeconds = 1.5;
bool g_cache_backgrounds = false;

std::string cache_value(const Context& ctx) {
    const auto p = ctx.store.prefetch().progress();
    if (!p.running) return T(p.note.empty() ? N_("Not run yet") : p.note);
    std::string v = Tf("{1} of {2}", {lib::format_count(p.done), lib::format_count(p.total)});
    if (!p.note.empty()) return v + " \xC2\xB7 " + T(p.note);
    if (p.done >= 20 && p.elapsed_ms > 0) {
        const double left = (double)p.elapsed_ms / 1000 / p.done * (double)(p.total - p.done);
        const std::string eta = duration_text(left);
        if (!eta.empty()) v += " \xC2\xB7 " + Tf("about {1} left", {eta});
    }
    return v;
}

void confirm_cache(const Context& ctx, const std::vector<Category>& categories, const std::string& what) {
    const auto cat = ctx.store.catalog();
    size_t titles = 0;
    for (Category c : categories) titles += cat->items(c).size();
    uint64_t free_bytes = 0;
    lib::free_space(ctx.storage().data_root(), free_bytes);
    const bool backgrounds = g_cache_backgrounds;
    const std::string hours = duration_text(titles * (kCacheSecondsPerTitle + (backgrounds ? kCacheBackgroundSeconds : 0)));
    const std::string size = lib::format_bytes(titles * (kCacheBytesPerTitle + (backgrounds ? kCacheBackgroundBytes : 0)));
    confirm(ctx, N_("Cache images & info?"),
        T(what) + ": " + titles_text(titles) + ". " +
        Tf(backgrounds ? N_("Their details, covers and screenshot thumbnails, and thumbnails of their XMB backgrounds, are "
                         "downloaded and kept, compressed: about {1} ({2} free).")
                       : N_("Their details, covers and screenshot thumbnails are downloaded and kept, compressed: about {1} "
                         "({2} free)."),
           {size, lib::format_bytes(free_bytes)}) + " " +
        Tf("It takes {1} and runs while PKG Manager is open; titles already cached are skipped, so it can be stopped and "
           "started again. Full-screen pictures are fetched when you open them. It stops if less than 1 GB is left.",
           {hours.empty() ? std::string(T("a while")) : Tf("about {1}", {hours})}),
        N_("Start"), [categories, backgrounds, &ctx = ctx] {
            store::prefetch::Options options;
            options.backgrounds = backgrounds;
            if (ctx.store.prefetch().start(categories, options)) ctx.app.toast(N_("Caching images & info in the background."));
            else ctx.app.toast(N_("Caching is already running."));
        });
}

void open_cache_menu(const Context& ctx) {
    if (ctx.store.prefetch().progress().running) {
        confirm(ctx, N_("Stop caching?"), N_("What is cached so far is kept; starting again continues from there."), N_("Stop"),
                [&ctx = ctx] { ctx.store.prefetch().stop(); });
        return;
    }
    const auto cat = ctx.store.catalog();
    const auto tabs = visible_categories(ctx);
    size_t all = 0;
    for (Category c : tabs) all += cat->items(c).size();
    std::vector<MenuItem> choices;
    MenuItem backgrounds{N_("XMB background thumbnails"), [] { return std::string(g_cache_backgrounds ? N_("On") : N_("Off")); },
                         [] { g_cache_backgrounds = !g_cache_backgrounds; }, [](int) { g_cache_backgrounds = !g_cache_backgrounds; }};
    backgrounds.stay_open = true;
    choices.push_back(backgrounds);
    choices.push_back({N_("Every tab"), [all] { return lib::format_count(all); }, [tabs, &ctx = ctx] { confirm_cache(ctx, tabs, N_("Every tab")); }, nullptr});
    for (Category c : tabs) {
        const size_t n = cat->items(c).size();
        choices.push_back({store::category_name(c), [n] { return lib::format_count(n); },
                           [c, &ctx = ctx] { confirm_cache(ctx, {c}, store::category_name(c)); }, nullptr});
    }
    open_menu(ctx, N_("Cache images & info"), std::move(choices), N_("Which titles to cache? Covers, details and screenshot thumbnails "
              "are kept on the hard disk so the store's pages show them without waiting. XMB background thumbnails are "
              "slow (a 1-2 MB download each); when off, a page makes its own when opened."));
}

namespace {
struct SettingsPlace {
    int section = 0, offset = 0;
};
SettingsPlace g_settings_place;
}

class SettingsScreen : public Screen {
public:
    SettingsScreen(const Context& context, int tab) : Screen(context), tab_(tab) {
        section_ = g_settings_place.section;
        offset_ = g_settings_place.offset;
        build();
        place();
    }

    int tab() const override { return tab_; }

    std::string subject() const override {
        if (in_list_) return section_ < (int)heads_.size() ? rows_[heads_[section_]].label : "";
        return index_ >= 0 && index_ < (int)rows_.size() ? rows_[index_].label : "";
    }

    bool point_at(int id) override {
        if (id >= kSectionId) {
            const int k = id - kSectionId;
            if (k < 0 || k >= (int)heads_.size()) return false;
            if (k != section_) offset_ = 0;
            section_ = k;
            in_list_ = true;
            place();
            return true;
        }
        if (id < section_begin(section_) || id >= section_end(section_) || rows_[id].heading) return false;
        offset_ = id - section_begin(section_);
        in_list_ = false;
        place();
        return true;
    }
    bool click(int id, int x, int) override {
        if (id >= kSectionId || !point_at(id)) return false;
        Row& r = rows_[index_];
        if (r.activate || !r.adjust) return false;
        const Metrics& m = ctx.metrics;
        const std::string v = "\xE2\x80\xB9  " + std::string(T(r.value)) + "  \xE2\x80\xBA";
        const int right = m.margin_x + m.content_w - 30, vw = gfx::text_width(Face::SansSemiBold, m.body_px, v);
        r.adjust(x >= right - vw && x < right - vw / 2 ? -1 : 1);
        sound(Sfx::Adjust);
        build();
        return true;
    }

    void update(const Input& in) override {
        if (in.press(kCircle)) {
            if (!in_list_) {
                in_list_ = true;
                sound(Sfx::Back);
                return;
            }
            ctx.app.switch_tab(0);
            return;
        }
        build();
        place();
        const int sections = (int)heads_.size();
        if (in_list_) {
            const int was = section_;
            if (in.repeat(kUp) && section_ > 0) --section_;
            if (in.repeat(kDown) && section_ < sections - 1) ++section_;
            if (section_ != was) {
                offset_ = 0;
                place();
                sound(Sfx::Move);
            }
            if ((in.press(kCross) || in.repeat(kRight)) && section_end(section_) > section_begin(section_)) {
                in_list_ = false;
                sound(Sfx::Select);
            }
            return;
        }
        const int count = section_end(section_) - section_begin(section_);
        const int was = offset_;
        if (in.repeat(kUp) && offset_ > 0) --offset_;
        if (in.repeat(kDown) && offset_ < count - 1) ++offset_;
        if (offset_ != was) {
            place();
            sound(Sfx::Move);
        }
        Row& r = rows_[index_];
        if (in.press(kCross) && r.activate) r.activate();
        if (r.adjust && (in.repeat(kLeft) || in.repeat(kRight))) {
            r.adjust(in.repeat(kRight) ? 1 : -1);
            sound(Sfx::Adjust);
            build();
        } else if (in.press(kLeft)) {
            in_list_ = true;
            sound(Sfx::Back);
        }
    }

    std::vector<Hint> hints() const override {
        if (in_list_) return {{kCircle, N_("Back")}, {kCross, N_("Select")}};
        return {{kCircle, N_("Sections")}, {kCross, N_("Select")}};
    }

    void draw(Canvas& c) override {
        const Theme& t = theme();
        const bool classic = style().classic;
        const Metrics& m = ctx.metrics;
        const int body = m.body_px;
        gfx::draw_text(c, Face::SansBold, classic ? 40 : 44, m.margin_x, m.content_top, T("Settings"), t.text);
        const int line = gfx::font_metrics(Face::SansSemiBold, body).line_height;
        const int view_top = m.settings_top, view_h = m.footer_top - 14 - view_top;
        const int list_w = std::max(280, m.content_w * 3 / 10), gap = 32;
        {
            int y = view_top + 8;
            for (int k = 0; k < (int)heads_.size(); ++k) {
                const Rect row{m.margin_x, y, list_w, kRowH - 12};
                ctx.app.add_target(row, kSectionId + k);
                const bool current = k == section_, focused = current && in_list_;
                const Color ink = focused && !classic ? t.accent_text : current ? t.text : t.muted;
                if (focused) {
                    if (classic) {
                        c.fill_rounded(row, 14, t.surface_hi);
                        c.stroke_rounded({row.x - 3, row.y - 3, row.w + 6, row.h + 6}, 17, 3, t.focus);
                    } else {
                        c.fill_rounded(row, 12, t.accent);
                    }
                } else if (current) {
                    c.fill_rounded(row, 12, gfx::with_alpha(t.surface, 200));
                    c.fill_rounded({row.x, row.y + 14, 5, row.h - 28}, 2, t.accent);
                }
                const std::string label = gfx::ellipsize(Face::SansSemiBold, body, T(rows_[heads_[k]].label), row.w - 60);
                gfx::draw_text(c, Face::SansSemiBold, body, row.x + 30, row.y + (row.h - line) / 2, label, ink);
                y += kRowH;
            }
        }
        const int pane_x = m.margin_x + list_w + gap, pane_w = m.content_w - list_w - gap;
        const int first = section_begin(section_), last = section_end(section_);
        const int total = 8 + (last - first) * kRowH;
        const int selected_top = 8 + (index_ - first) * kRowH;
        if (in_list_) scroll_ = 0;
        if (selected_top - 6 < scroll_) scroll_ = selected_top - 6;
        if (selected_top + kRowH > scroll_ + view_h) scroll_ = selected_top + kRowH - view_h;
        scroll_ = std::max(0, std::min(scroll_, std::max(0, total - view_h)));
        int y = view_top + 8 - scroll_;
        const Rect view{pane_x - 8, view_top, pane_w + 16, view_h};
        c.push_clip(view);
        for (int i = first; i < last; ++i) {
            const Row& r = rows_[i];
            const std::string label = T(r.label);
            const bool on = i == index_ && !in_list_;
            const Rect row{pane_x, y, pane_w, kRowH - 12};
            const Rect shown = row.intersect(view);
            if (!shown.empty()) ctx.app.add_target(shown, i, shown.h != row.h);
            const Color ink = on && !classic ? t.accent_text : t.text;
            if (classic) {
                c.fill_rounded(row, 14, on ? t.surface_hi : gfx::with_alpha(t.surface, 170));
                if (on) c.stroke_rounded({row.x - 3, row.y - 3, row.w + 6, row.h + 6}, 17, 3, t.focus);
            } else {
                c.fill_rounded(row, 12, on ? t.accent : gfx::with_alpha(t.surface, in_list_ ? 140 : 200));
            }
            const int ty = row.y + (row.h - line) / 2;
            const int lw = gfx::text_width(Face::SansSemiBold, body, label);
            gfx::draw_text(c, Face::SansSemiBold, body, row.x + 30, ty, label, ink);
            if (!r.value.empty()) {
                std::string v = T(r.value);
                if (r.adjust) v = "\xE2\x80\xB9  " + v + "  \xE2\x80\xBA";
                const int avail = row.w - 60 - lw - 40;
                v = gfx::ellipsize(Face::SansSemiBold, body, v, avail);
                const int vw = gfx::text_width(Face::SansSemiBold, body, v);
                gfx::draw_text(c, Face::SansSemiBold, body, row.right() - 30 - vw, ty, v, on ? ink : t.muted);
            }
            if (r.progress >= 0)
                draw_progress(c, {row.x + 30, row.bottom() - 12, row.w - 60, 6}, r.progress, on && !classic ? ink : 0);
            y += kRowH;
        }
        c.pop_clip();
        if (total > view_h) {
            const int h = std::max(40, view_h * view_h / total);
            const int at = view_top + (int)((int64_t)(view_h - h) * scroll_ / std::max(1, total - view_h));
            c.fill_rounded({m.right + 14, view_top, 6, view_h}, 3, gfx::with_alpha(t.text, 30));
            c.fill_rounded({m.right + 14, at, 6, h}, 3, gfx::with_alpha(t.text, 140));
        }
    }

private:
    static constexpr int kRowH = 76;
    static constexpr int kSectionId = 1000;
    int scroll_ = 0;
    std::vector<int> heads_;
    int section_ = 0, offset_ = 0;
    bool in_list_ = true;
    int section_begin(int k) const { return k < (int)heads_.size() ? heads_[k] + 1 : 0; }
    int section_end(int k) const {
        return k + 1 < (int)heads_.size() ? heads_[k + 1] : k < (int)heads_.size() ? (int)rows_.size() : 0;
    }
    void place() {
        section_ = std::max(0, std::min(section_, (int)heads_.size() - 1));
        const int count = section_end(section_) - section_begin(section_);
        offset_ = std::max(0, std::min(offset_, count - 1));
        index_ = section_begin(section_) + offset_;
        g_settings_place = {section_, offset_};
    }
    struct Row {
        std::string label, value;
        std::function<void()> activate;
        std::function<void(int)> adjust;
        bool heading = false;
        float progress = -1;
    };

    void build() {
        auto cat = ctx.store.catalog();
        auto& cfg = cat->config();
        rows_.clear();
        auto onoff = [](bool b) { return std::string(b ? N_("On") : N_("Off")); };

        rows_.push_back({N_("Downloads"), "", nullptr, nullptr, true});
        if (ctx.content.caps().usb_destination) {
            std::string where = N_("Console");
            if (cfg.download_to_usb) {
                where = cfg.download_path.empty() ? std::string(N_("USB drive")) : store::destination_label(cfg.download_path);
                if (!cfg.download_path.empty() && !store::destination_available(cfg.download_path))
                    where = Tf("{1} is not connected", {where});
            }
            rows_.push_back({N_("Download destination"), where, [&ctx = ctx] { open_download_location_menu(ctx); }, nullptr, false});
        } else {
            rows_.push_back({N_("Download folder"), store::console_download_path(), [&ctx = ctx] {
                std::string problem;
                if (!ctx.content.show_in_folder(store::console_download_path(), problem)) ctx.app.toast(T(problem));
            }, nullptr, false});
        }
        rows_.push_back({N_("Connections per download"),
                         std::to_string(cfg.connections) + (cfg.connections == 1 ? " " + std::string(T("(slowest)")) : ""), nullptr,
                         [cat](int dir) {
                             cat->config().connections = std::max(1, std::min(8, cat->config().connections + dir));
                             cat->save_config();
                         },
                         false});
        rows_.push_back({N_("Content"), "", nullptr, nullptr, true});
        rows_.push_back({N_("Content sources"), "", [&ctx = ctx] { open_content_sources(ctx); }, nullptr, false});
        rows_.push_back({N_("Populate via web"), onoff(cfg.populate_via_web), nullptr,
                         [cat](int) {
                             cat->config().populate_via_web = !cat->config().populate_via_web;
                             cat->save_config();
                         },
                         false});
        rows_.push_back({N_("Reload content lists"), titles_text(cat->total()),
                         [&ctx = ctx] { reload_catalog(ctx); ctx.app.toast(N_("Reloading\xE2\x80\xA6")); }, nullptr, false});
        rows_.push_back({N_("Refresh lists"), g_refreshing ? N_("Refreshing\xE2\x80\xA6") : N_("Download changes"),
                         [&ctx = ctx] { reload_catalog(ctx, true); ctx.app.toast(N_("Refreshing the lists\xE2\x80\xA6")); }, nullptr, false});
        rows_.push_back({N_("Update lists at start"), onoff(cfg.auto_refresh_lists), nullptr,
                         [cat](int) {
                             cat->config().auto_refresh_lists = !cat->config().auto_refresh_lists;
                             cat->save_config();
                         },
                         false});
        {
            const auto cache = ctx.store.prefetch().progress();
            const float done = cache.running && cache.total ? (float)cache.done / (float)cache.total : -1.f;
            rows_.push_back({N_("Cache images & info"), cache_value(ctx), [&ctx = ctx] { open_cache_menu(ctx); }, nullptr, false, done});
        }

        rows_.push_back({N_("Appearance"), "", nullptr, nullptr, true});
        rows_.push_back({N_("Theme"), theme_label(theme_from_name(cfg.theme)), nullptr,
                         [cat, &ctx = ctx](int step) {
                             const ThemeId next = next_theme(theme_from_name(cat->config().theme), step);
                             cat->config().theme = theme_name(next);
                             cat->config().theme_chosen = true;
                             apply_appearance(ctx, cat->config());
                             cat->save_config();
                         },
                         false});
        {
            const ThemeId id = theme_from_name(cfg.theme);
            if (palette_count(id) > 1)
                rows_.push_back({N_("Colours"), palette_label(id, palette_index()), nullptr,
                                 [cat, id, &ctx = ctx](int step) {
                                     const int n = palette_count(id);
                                     const int next = (palette_index() + step + n) % n;
                                     if (next == 0) cat->config().palettes.erase(theme_name(id));
                                     else cat->config().palettes[theme_name(id)] = next;
                                     apply_appearance(ctx, cat->config());
                                     cat->save_config();
                                 },
                                 false});
        }
        rows_.push_back({N_("Grid size"), Tf("{1} a row", {std::to_string(ctx.metrics.grid_columns(cfg.grid_columns))}), nullptr,
                         [cat, &ctx = ctx](int step) {
                             auto& c = cat->config();
                             c.grid_columns = std::max(kMinColumns, std::min(kMaxColumns, c.grid_columns + step));
                             apply_appearance(ctx, c);
                             cat->save_config();
                         },
                         false});

        rows_.push_back({N_("Cache covers automatically"), onoff(cfg.auto_cache_covers), nullptr,
                         [cat, &ctx = ctx](int) {
                             cat->config().auto_cache_covers = !cat->config().auto_cache_covers;
                             ctx.store.cover_warmer().set_enabled(cat->config().auto_cache_covers);
                             cat->save_config();
                         },
                         false});

        if (ctx.display().offers_resolution_choice()) {
            static int full = -1;
            if (full < 0) full = ctx.display().full_resolution() ? 1 : 0;
            rows_.push_back({N_("Resolution"), full ? N_("1080p (sharper)") : N_("720p (smoother)"), nullptr,
                             [&ctx = ctx](int) {
                                 full = !full;
                                 ctx.display().set_full_resolution(full != 0);
                                 ctx.app.toast(N_("Restart PKG Manager to use the new resolution."));
                             },
                             false});
        }
        rows_.push_back({N_("Sound"), "", nullptr, nullptr, true});
        rows_.push_back({N_("Sound effects"), onoff(cfg.sound_effects), nullptr,
                         [cat](int) {
                             cat->config().sound_effects = !cat->config().sound_effects;
                             apply_sound(cat->config());
                             cat->save_config();
                         },
                         false});
        rows_.push_back({N_("Music"), lib::audio::track_label(lib::audio::track_from_name(cfg.music)), nullptr,
                         [cat](int step) {
                             const auto next = lib::audio::next_track(lib::audio::track_from_name(cat->config().music), step);
                             cat->config().music = lib::audio::track_name(next);
                             apply_sound(cat->config());
                             cat->save_config();
                         },
                         false});
        if (lib::audio::track_from_name(cfg.music) != lib::audio::Track::Off)
            rows_.push_back({N_("Music volume"), std::to_string(cfg.music_volume) + "%", nullptr,
                             [cat](int step) {
                                 auto& c = cat->config();
                                 c.music_volume = std::max(10, std::min(100, c.music_volume + 10 * step));
                                 apply_sound(c);
                                 cat->save_config();
                             },
                             false});

        rows_.push_back({N_("Defaults"), "", nullptr, nullptr, true});
        rows_.push_back({N_("Sort by"), sort_name(cfg.sort), nullptr,
                         [cat](int step) {
                             auto& c = cat->config();
                             int i = 0;
                             for (int k = 0; k < kSortCount; ++k)
                                 if (c.sort == kSorts[k]) i = k;
                             const bool was_score = store::score_sort(c.sort) != store::ScoreSort::None;
                             c.sort = kSorts[(i + step + kSortCount) % kSortCount];
                             const bool is_score = store::score_sort(c.sort) != store::ScoreSort::None;
                             if (is_score != was_score) c.ascending = !is_score;
                             c.sort_chosen = true;
                             cat->save_config();
                         },
                         false});
        rows_.push_back({N_("Order"), cfg.ascending ? N_("Ascending") : N_("Descending"), nullptr,
                         [cat](int) {
                             cat->config().ascending = !cat->config().ascending;
                             cat->config().sort_chosen = true;
                             cat->save_config();
                         },
                         false});
        {
            const auto names = tab_names(ctx);
            std::string shown = names.empty() ? std::string() : names[0];
            for (const auto& n : names)
                if (n == cfg.start_tab) shown = n;
            rows_.push_back({N_("Start on"), shown, nullptr,
                             [cat, names](int step) {
                                 if (names.empty()) return;
                                 int i = 0;
                                 for (int k = 0; k < (int)names.size(); ++k)
                                     if (names[k] == cat->config().start_tab) i = k;
                                 i = (i + step + (int)names.size()) % (int)names.size();
                                 cat->config().start_tab = i == 0 ? std::string() : names[i];
                                 cat->save_config();
                             },
                             false});
        }
        rows_.push_back({N_("Regions"), regions_text(cfg), [&ctx = ctx] { open_regions_menu(ctx); }, nullptr, false});
        rows_.push_back({N_("Language"), language_name(cfg.language), [&ctx = ctx] { open_language_menu(ctx); },
                         [cat, &ctx = ctx](int step) {
                             size_t count = 0;
                             const lib::Language* all = lib::languages(count);
                             size_t i = 0;
                             for (size_t k = 0; k < count; ++k)
                                 if (cat->config().language == all[k].code) i = k;
                             cat->config().language = all[(i + count + (size_t)step) % count].code;
                             apply_appearance(ctx, cat->config());
                             cat->save_config();
                         },
                         false});
        rows_.push_back({N_("System"), "", nullptr, nullptr, true});
        rows_.push_back({N_("Debug logging"), onoff(cfg.debug_log), nullptr,
                         [cat](int) {
                             cat->config().debug_log = !cat->config().debug_log;
                             lib::log_set_debug(cat->config().debug_log);
                             cat->save_config();
                         },
                         false});
        if (ctx.content.caps().self_update)
            rows_.push_back({N_("Software update"), update_value(ctx), [&ctx = ctx] { update_action(ctx); }, nullptr, false});
        rows_.push_back({"About PKG Manager", "", [&ctx = ctx] { open_about(ctx); }, nullptr, false});
        heads_.clear();
        for (int i = 0; i < (int)rows_.size(); ++i)
            if (rows_[i].heading) heads_.push_back(i);
    }

    static std::string update_value(const Context& ctx) {
        using S = store::updater::State;
        switch (ctx.store.updater().state()) {
            case S::Idle: return N_("Check now");
            case S::Checking: return N_("Checking\xE2\x80\xA6");
            case S::Current: return Tf("Up to date ({1})", {ctx.store.updater().current_version()});
            case S::Available: return Tf("{1} available", {ctx.store.updater().available_version()});
            case S::Downloading: {
                uint64_t done = 0, total = 0;
                ctx.store.updater().progress(done, total);
                return total ? std::to_string((int)(done * 100 / total)) + "%" : lib::format_bytes(done);
            }
            case S::Downloaded: return N_("Ready to install");
            case S::Failed: return N_("Failed: select to try again");
        }
        return std::string();
    }

    static void update_action(const Context& ctx) {
        using S = store::updater::State;
        const std::string where = std::string(ctx.content.update_source().file);
        const std::string installer = ctx.content.strings().update_installer;
        switch (ctx.store.updater().state()) {
            case S::Available:
                open_menu(ctx, Tf("Download PKG Manager {1}?", {ctx.store.updater().available_version()}),
                          {{N_("Download"), nullptr, [&ctx = ctx] { ctx.store.updater().download(); }, nullptr},
                           {N_("Not now"), nullptr, [] {}, nullptr}},
                          Tf("It is saved to {1} and checked. Then close PKG Manager and install it from {2}. PKG Manager does not "
                             "install its own updates.", {where, installer}));
                return;
            case S::Downloading:
                open_menu(ctx, N_("Stop the download?"),
                          {{N_("Stop"), nullptr, [&ctx = ctx] { ctx.store.updater().cancel(); }, nullptr},
                           {N_("Keep downloading"), nullptr, [] {}, nullptr}}, "");
                return;
            case S::Downloaded:
                if (ctx.store.updater().queued()) {
                    show_install_help(ctx, ctx.store.updater().self_item(), "");
                    return;
                }
                open_menu(ctx, N_("Update ready"), {{N_("Close"), nullptr, [] {}, nullptr}},
                          Tf("PKG Manager {1} is saved to {2}. Close PKG Manager, then install it from {3}.",
                             {ctx.store.updater().available_version(), where, installer}));
                return;
            case S::Checking:
                return;
            case S::Failed:
                ctx.app.toast(ctx.store.updater().error());
                ctx.store.updater().check();
                return;
            default:
                ctx.store.updater().check();
        }
    }

    static void open_about(const Context& ctx);

    int tab_;
    std::vector<Row> rows_;
    int index_ = 1;
};

void SettingsScreen::open_about(const Context& ctx) { ctx.app.push(make_about_screen(ctx)); }

namespace detail {
std::unique_ptr<Screen> make_settings_screen(const Context& ctx, int tab) {
    return std::make_unique<SettingsScreen>(ctx, tab);
}
}

}
