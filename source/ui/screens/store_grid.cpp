#include "ui/screens/common.h"
#include "core/i18n.h"
#include "ui/screens/backdrop.h"
#include "ui/sound.h"
#include "pal/services.h"

namespace ui {
using namespace detail;

namespace {

std::string action_text(const Context& ctx, const Item& it, const StatusInfo& s) {
    switch (s.status) {
        case Status::Installed: return T("Open \xC2\xB7 installed, launch it");
        case Status::Installing: return T("Open \xC2\xB7 installation in progress");
        case Status::InstallIssue: return T("Open \xC2\xB7 resolve installation");
        case Status::Downloaded:
            return ctx.content.caps().installs ? T("Open \xC2\xB7 ready to install") : T("Open \xC2\xB7 downloaded");
        case Status::InXmb: return T("Open \xC2\xB7 install it from the XMB");
        case Status::InXmbDownload: return T("Open \xC2\xB7 downloading in the XMB");
        case Status::Partial: return T("Open \xC2\xB7 continue download");
        case Status::Queued:
        case Status::Downloading: return T("Open \xC2\xB7 downloading");
        case Status::Paused: return T("Open \xC2\xB7 paused");
        default: return Tf("Open \xC2\xB7 download ({1})", {size_text(it.size)});
    }
}

constexpr uint64_t kZoomMs = 180;
constexpr float kScrollMs = 70;
constexpr uint64_t kGlideGapMs = 250;
constexpr size_t kPreloadBytes = 12u * 1024 * 1024;
constexpr int kAheadPerBehind = 3;

struct CoversPassing {
    explicit CoversPassing(bool on) { set_covers_passing(on); }
    ~CoversPassing() { set_covers_passing(false); }
    CoversPassing(const CoversPassing&) = delete;
    CoversPassing& operator=(const CoversPassing&) = delete;
};

class StoreScreen : public Screen {
public:
    StoreScreen(const Context& context, int tab, Category category) : Screen(context), tab_(tab), category_(category) { rebuild(); }

    int tab() const override { return tab_; }
    bool own_background() const override { return true; }
    bool animating() const override { return g_loading || moving_ || drew_passing_; }

    std::vector<Hint> hints() const override {
        if (order_.empty() && !g_loading)
            return {{kCircle, N_("Quit")}, {kTriangle, N_("Sort & filter")}, {kSquare, N_("Search")}};
        return {{kCircle, N_("Quit")}, {kTriangle, N_("Sort & filter")}, {kSquare, N_("Search")}, {kStart, N_("Queue")},
                {kCross, N_("Open")}};
    }

    void resumed() override {
        forget_file_states();
        store::refresh_installed();
        if (order_key() != built_key_) rebuild();
    }

    void update(const Input& in) override {
        if (in.press(kCircle)) {
            std::string note;
            if (ctx.store.downloads().active() > 0) {
                int waiting = 0;
                const store::Job* current = nullptr;
                const auto jobs = ctx.store.downloads().snapshot();
                for (const auto& job : jobs) {
                    if (job.state == store::JobState::Downloading && !current) current = &job;
                    else if (job.state == store::JobState::Queued) ++waiting;
                }
                if (current) {
                    note = current->total > 0
                        ? Tf("{1} ({2}%) is downloading.",
                             {current->item.name, std::to_string((int)(current->done * 100 / current->total))})
                        : Tf("{1} is downloading.", {current->item.name});
                    if (waiting > 0)
                        note += " " + Tn(waiting, "{1} more waiting.", "{1} more waiting.", {std::to_string(waiting)});
                } else {
                    note = Tn(waiting, "{1} download is waiting.", "{1} downloads are waiting.", {std::to_string(waiting)});
                }
                note += std::string("\n") + T("It continues from where it stopped the next time you open PKG Manager. Installs "
                                              "the console has started carry on.");
            }
            std::vector<MenuItem> items;
            items.push_back({note.empty() ? N_("Cancel") : N_("Stay"), nullptr, [] {}, nullptr});
            const std::vector<Item> handover = handover_items();
            if (!handover.empty()) {
                note += std::string("\n") +
                        T("Or hand them to the PS3's Download Manager: it downloads them while PKG Manager is closed, "
                          "from the start, after you restart the console.");
                const int left = ctx.store.downloads().active() - (int)handover.size();
                if (left > 0)
                    note += " " + Tn(left, "{1} of them cannot be handed over and stays in PKG Manager's downloads.",
                                     "{1} of them cannot be handed over and stay in PKG Manager's downloads.",
                                     {std::to_string(left)});
                items.push_back({Tn((int)handover.size(), "Hand {1} download to the PS3 and quit",
                                    "Hand {1} downloads to the PS3 and quit", {std::to_string(handover.size())}),
                                 nullptr, [this, handover] { hand_over_and_quit(handover); }, nullptr});
            }
            MenuItem leave{N_("Quit"), nullptr, [&ctx = ctx] { ctx.app.quit(); }, nullptr};
            leave.destructive = true;
            items.push_back(std::move(leave));
            open_menu(ctx, N_("Quit PKG Manager?"), std::move(items), note);
            return;
        }
        if (in.press(kTriangle)) {
            open_options_menu(ctx, category_);
            return;
        }
        if (in.press(kSquare) || in.press(kSelect)) {
            open_keyboard(ctx, N_("Search by name or title ID"), g_search, KeyboardKind::Text, [](const std::string& text) {
                g_search = lib::trim(text);
            });
            return;
        }
        if (order_.empty()) return;
        nav_.update(in, (int)order_.size(), cols(), rows());
        if (arcade()) {
            const int was = nav_.index;
            if (in.repeat(kLeft)) nav_.index = std::max(0, nav_.index - rows());
            if (in.repeat(kRight)) nav_.index = std::min((int)order_.size() - 1, nav_.index + rows());
            nav_.clamp((int)order_.size(), cols(), rows());
            if (nav_.index != was) sound(Sfx::Move);
        }
        if (in.press(kCross)) ctx.app.push(make_details_screen(ctx, current()));
        else if (in.press(kStart)) {
            const Item& it = current();
            if (store::is_installed(it)) ctx.app.toast(Tf("{1} is already installed.", {it.name}));
            else if (file_state(ctx, it) == store::Downloads::FileState::Complete)
                run_install(ctx, store::package_path(it), it);
            else get_item_direct(ctx, it);
        }
    }

    std::string subject() const override { return order_.empty() ? "" : current().name; }

    bool point_at(int id) override {
        if (id < 0 || id >= (int)order_.size()) return false;
        nav_.index = id;
        nav_.clamp((int)order_.size(), cols(), rows());
        return true;
    }

    void draw(Canvas& c) override {
        const Theme& t = theme();
        const uint64_t drawn_at = ctx.clock().now_ms();
        if (nav_.index != zoom_index_ && zoom_index_ >= 0 && drawn_at - last_move_ms_ < kZoomMs + 60)
            passing_until_ = drawn_at + kGlideGapMs;
        const bool passing = drawn_at < passing_until_;
        drew_passing_ = passing;
        const CoversPassing covers_passing(passing);
        const auto cat = ctx.store.catalog();
        const bool with_panel = cat->loaded() && cat->total() > 0 && !order_.empty() && arcade();
        const BackdropPanel panel = panel_box();
        const Style& st = style();
        {
            gfx::draw_stats::SectionScope timed_backdrop(gfx::draw_stats::kSecBackdrop);
            panel_baked_ = backdrop_.draw(ctx, c, order_.empty() ? "" : store::cover_source(current()),
                                          with_panel ? &panel : nullptr,
                                          st.classic ? 0 : st.grid_backdrop ? 1 : -1);
        }
        const bool hero = !arcade() && st.layout == StoreLayout::Hero;
        const Metrics& m = ctx.metrics;
        const int grid_x = m.margin_x, grid_right = m.right;
        if (!cat->loaded()) {
            draw_loading(c, m, {0, m.content_top, c.width(), m.footer_top - m.content_top}, N_("Reading your content lists\xE2\x80\xA6"));
            return;
        }
        if (cat->total() == 0) {
            std::string body =
                Tf("Add content list URLs in Settings > Content sources, or place GAMES.json and other category files in {1}.",
                   {lib::join_path(ctx.storage().data_root(), "ContentJSONs")});
            for (const auto& p : cat->problems()) body += "  " + T(p) + ".";
            draw_message(c, m, {0, m.content_top, c.width(), m.footer_top - m.content_top}, N_("No content yet"), body);
            return;
        }

        const int y0 = m.content_top;
        int x = grid_x;
        if (!hero) {
        std::string heading = T(store::category_name(category_));
        if (category_ == Category::Homebrew && cat->config().homebrew_category != "All")
            heading += " / " + T(cat->config().homebrew_category);
        x += gfx::draw_text(c, Face::SansBold, 40, x, y0, heading, t.text) + 20;
        const std::string count = titles_text(order_.size());
        gfx::draw_text(c, Face::Sans, m.small_px, x, y0 + 14, count, t.muted);
        x += gfx::text_width(Face::Sans, m.small_px, count) + 20;
        if (!g_search.empty()) {
            const std::string search = Tf("Search: {1}", {gfx::ellipsize(Face::SansSemiBold, 22, g_search, 300)});
            if (st.classic || arcade()) draw_chip(c, x, y0 + 8, search, t.accent_text, t.accent);
            else gfx::draw_text(c, Face::SansSemiBold, m.small_px, x, y0 + 14, search, t.text);
        }
        const std::string sort = sort_label();
        gfx::draw_text(c, Face::Sans, m.small_px, (arcade() ? m.arcade_panel_x - 40 : grid_right) - gfx::text_width(Face::Sans, m.small_px, sort), y0 + 14, sort,
                       t.faint);
        }

        if (order_.empty()) {
            std::string why;
            switch (empty_reason_) {
                case Empty::Search: why = Tf("No title's name contains \"{1}\", and no title ID starts with it.", {g_search}); break;
                case Empty::SearchElsewhere:
                    why = Tf("Titles match \"{1}\" only in regions turned off in Sort & filter.", {g_search});
                    break;
                case Empty::Scores: why = T("No title here passes the score filters in Sort & filter."); break;
                case Empty::Installed: why = T("Nothing here is installed. Installed only is on in Sort & filter."); break;
                default: why = T("No titles here in the regions chosen in Sort & filter."); break;
            }
            draw_message(c, m, {grid_x, m.list_y, grid_right - grid_x, 2 * square_row_pitch()}, N_("Nothing matches"), why);
            return;
        }

        const auto jobs = ctx.store.downloads().snapshot();
        const auto& items = cat->items(category_);
        if (arcade()) {
            draw_arcade_list(c, items, jobs);
            draw_panel_for(c, current(), full_status(ctx, current(), jobs));
            return;
        }
        if (!order_shared_) order_shared_ = std::make_shared<const std::vector<int>>(order_);
        ctx.store.cover_warmer().set_view(category_, order_shared_, (size_t)nav_.index);
        const uint64_t now = ctx.clock().now_ms();
        if (nav_.index != zoom_index_) {
            const float left = zoom_of(zoom_index_, now);
            const bool quick = zoom_index_ >= 0 && now - last_move_ms_ < kZoomMs + 60;
            last_move_ms_ = now;
            if (zoom_index_ >= 0) moved_down_ = nav_.index > zoom_index_;
            zoom_prev_ = zoom_index_;
            zoom_prev_from_ = quick ? 0.f : left;
            zoom_index_ = nav_.index;
            zoom_since_ = quick ? now - kZoomMs : now;
        }
        const Grid g = grid();
        const int pitch = g.row_pitch, col_pitch = g.col_pitch, box_w = g.box_w, grid_y = m.grid_y;
        const int cells_x = g.x;
        const int clip_top = grid_y - 36;
        const int clip_bottom = grid_clip_bottom();
        const float target = (float)(nav_.top_row * pitch);
        if (target != scroll_target_) {
            if (now - target_since_ < kGlideGapMs) scroll_ = target;
            scroll_target_ = target;
            target_since_ = now;
        }
        const float dt = (float)std::min<uint64_t>(100, now - last_draw_ms_);
        last_draw_ms_ = now;
        if (fabsf(target - scroll_) > 3 * pitch) scroll_ = target;
        else scroll_ += (target - scroll_) * (1.f - expf(-dt / kScrollMs));
        if (fabsf(target - scroll_) < 0.5f) scroll_ = target;
        const int scroll = (int)lroundf(scroll_);
        moving_ = scroll_ != target || now - zoom_since_ < kZoomMs || passing;

        const int n_cols = cols();
        const int box_h = g.box_h;
        const int first_row = std::max(0, scroll / pitch);
        const int last_row = (scroll + clip_bottom - grid_y) / pitch;
        const int first = first_row * n_cols;
        const int last = std::min((int)order_.size(), (last_row + 1) * n_cols);
        {
            gfx::draw_stats::SectionScope timed_ahead(gfx::draw_stats::kSecAhead);
            const int f = std::max(3, box_w * 3 / 100);
            const int cover_w = boxed() ? box_w - 2 * f : box_w;
            const int cover_h = boxed() ? box_h - 2 * f - std::max(14, box_w * 135 / 1000) : box_h;
            const gfx::Fit fit = boxed() ? gfx::Fit::Cover : gfx::Fit::Smart;
            const int total_rows = ((int)order_.size() + n_cols - 1) / n_cols;
            std::vector<int> rows_wanted;
            if (!passing) {
                const int budget = preload_covers(cover_w, cover_h);
                int ahead = 0, behind = 0, covers = 0;
                for (int k = 0; covers < budget; ++k) {
                    const int next_ahead = moved_down_ ? last_row + ahead + 1 : first_row - ahead - 1;
                    const int next_behind = moved_down_ ? first_row - behind - 1 : last_row + behind + 1;
                    const bool ahead_ok = next_ahead >= 0 && next_ahead < total_rows;
                    const bool behind_ok = next_behind >= 0 && next_behind < total_rows;
                    if (!ahead_ok && !behind_ok) break;
                    const bool take_ahead = ahead_ok && (!behind_ok || k % (kAheadPerBehind + 1) != kAheadPerBehind);
                    rows_wanted.push_back(take_ahead ? next_ahead : next_behind);
                    ++(take_ahead ? ahead : behind);
                    covers += n_cols;
                }
            }
            for (int k = (int)rows_wanted.size() - 1; k >= 0; --k) {
                const int row = rows_wanted[k];
                for (int i = row * n_cols; i < std::min((int)order_.size(), (row + 1) * n_cols); ++i) {
                    const std::string art = store::cover_source(items[order_[i]]);
                    if (!art.empty()) gfx::image_prefetch(art, cover_w, cover_h, fit, k + 1);
                }
            }
        }
        c.push_clip({0, clip_top, c.width(), clip_bottom - clip_top});
        auto rect_of = [&](int i) {
            const int col = i % n_cols, row = i / n_cols;
            return Rect{cells_x + col * col_pitch, grid_y + row * pitch - scroll, box_w, box_h};
        };
        auto grown = [&](const Rect& r, float z) {
            const int w = (int)lroundf(box_w * (1.f + z));
            const int h = boxed() ? box_height(w) : (int)lround((double)w * box_h / box_w);
            if (!st.classic && r.y <= grid_y) return Rect{r.x - (w - r.w) / 2, r.y, w, h};
            return Rect{r.x - (w - r.w) / 2, r.y - (h - r.h) / 2, w, h};
        };
        const Rect grid_clip{0, clip_top, c.width(), clip_bottom - clip_top};
        for (int i = first; i < last; ++i) {
            const Rect whole = rect_of(i), cell = whole.intersect(grid_clip);
            if (!cell.empty()) ctx.app.add_target(cell, i, cell.h != whole.h);
        }
        gfx::draw_stats::SectionScope timed_tiles(gfx::draw_stats::kSecTiles);
        for (int i = first; i < last; ++i) {
            if (i == nav_.index || i == zoom_prev_) continue;
            const Item& it = items[order_[i]];
            draw_tile(c, rect_of(i), it, full_status(ctx, it, jobs), false, 0);
        }
        if (zoom_prev_ >= first && zoom_prev_ < last && zoom_prev_ != nav_.index) {
            const Item& it = items[order_[zoom_prev_]];
            const float z = zoom_of(zoom_prev_, now);
            draw_tile(c, grown(rect_of(zoom_prev_), z), it, full_status(ctx, it, jobs), false, z > 0 ? box_w : 0);
        }
        if (nav_.index >= first && nav_.index < last) {
            const Item& it = current();
            const float z = zoom_of(nav_.index, now);
            const int final_w = (int)lroundf(box_w * (1.f + st.focus_zoom));
            draw_tile(c, grown(rect_of(nav_.index), z), it, full_status(ctx, it, jobs), true, final_w);
        }
        c.pop_clip();
        if (!hero)
            draw_scrollbar(c, {std::min(g.right + 34, m.right + 34), grid_y, 6, rows() * pitch - 40}, nav_.top_row,
                           rows(), ((int)order_.size() + n_cols - 1) / n_cols);
        if (hero) draw_hero(c, current(), full_status(ctx, current(), jobs));
        else if (st.layout == StoreLayout::Dense) draw_strip(c, current(), full_status(ctx, current(), jobs));
        if (!passing) gfx::image_urgent(store::cover_source(current()));
        if (lib::log_debug()) note_covers_shown(items, first, last, now);
    }

private:
    std::vector<Item> handover_items() const {
        std::vector<Item> out;
        if (!ctx.content.caps().background_download) return out;
        for (const auto& job : ctx.store.downloads().snapshot())
            if ((job.state == store::JobState::Downloading || job.state == store::JobState::Queued) &&
                ctx.content.background_download_problem(job.item).empty())
                out.push_back(job.item);
        return out;
    }

    void hand_over_and_quit(const std::vector<Item>& items) {
        if (handing_over_) return;
        handing_over_ = true;
        ctx.app.toast(Tn((int)items.size(), "Handing {1} download to the PS3...", "Handing {1} downloads to the PS3...",
                         {std::to_string(items.size())}));
        struct Result {
            std::vector<Item> added;
            std::string problems;
        };
        LOG("quit: handing %d download(s) to the XMB", (int)items.size());
        ctx.store.downloads().hold(true);
        lib::async<Result>(handover_token_,
            [items, &ctx = ctx] {
                Result r;
                for (const Item& item : items) {
                    const store::InstallResult added = ctx.content.download_in_background(item);
                    if (!added.ok) {
                        LOG("quit: %s not handed over: %s", item.name.c_str(), added.message.c_str());
                        r.problems += (r.problems.empty() ? "" : "\n") + added.message;
                        continue;
                    }
                    r.added.push_back(item);
                    LOG("quit: %s handed to the XMB's Download Manager", item.name.c_str());
                }
                for (const Item& item : r.added) ctx.store.downloads().cancel(item.url);
                for (const Item& item : r.added) {
                    const std::string path = store::package_path(item);
                    if (path.empty()) continue;
                    std::string problem;
                    bool deleted = false;
                    for (int waited = 0; waited <= 5000; waited += 100) {
                        if ((deleted = ctx.store.downloads().delete_files(path, problem))) break;
                        ctx.clock().sleep_ms(100);
                    }
                    if (!deleted) LOG("quit: partial file of %s kept: %s", item.name.c_str(), problem.c_str());
                }
                return r;
            },
            [this, &ctx = ctx](Result& r) {
                handing_over_ = false;
                if (r.problems.empty()) {
                    ctx.app.quit();
                    return;
                }
                ctx.store.downloads().hold(false);
                std::vector<MenuItem> items;
                items.push_back({N_("Stay"), nullptr, [] {}, nullptr});
                MenuItem leave{N_("Quit"), nullptr, [&ctx = ctx] { ctx.app.quit(); }, nullptr};
                leave.destructive = true;
                items.push_back(std::move(leave));
                open_menu(ctx, N_("Not every download was handed over"), std::move(items),
                          r.problems + "\n" + T("Those stay in PKG Manager's downloads and continue the next time you open it."));
            },
            3);
    }
    lib::CancelToken handover_token_ = lib::make_token();
    bool handing_over_ = false;

    const Item& current() const { return ctx.store.catalog()->items(category_)[order_[nav_.index]]; }

    float zoom_of(int i, uint64_t now) const {
        const float t = std::min(1.f, (float)(now - zoom_since_) / kZoomMs);
        const float e = 1.f - (1.f - t) * (1.f - t) * (1.f - t);
        if (i == zoom_index_) return style().focus_zoom * e;
        if (i == zoom_prev_) return zoom_prev_from_ * (1.f - e);
        return 0.f;
    }

    std::string sort_label() const {
        const auto& cfg = ctx.store.catalog()->config();
        if (g_lucky) return Tn((int)order_.size(), "{1} random title", "{1} random titles", {std::to_string(order_.size())});
        if (!has_scores(category_) && store::score_sort(cfg.sort) != store::ScoreSort::None)
            return Tf("Sorted by {1}", {T("name")});
        const char* by = cfg.sort == "size" ? N_("size") : cfg.sort == "region" ? N_("region") : cfg.sort == "titleid" ? N_("title ID")
                       : cfg.sort == "critic" ? N_("critic score") : cfg.sort == "user" ? N_("user score")
                       : cfg.sort == "popularity" ? N_("popularity") : cfg.sort == "year" ? N_("release year") : "name";
        const bool natural = store::score_sort(cfg.sort) != store::ScoreSort::None ? !cfg.ascending : cfg.ascending;
        return Tf(natural ? "Sorted by {1}" : N_("Sorted by {1}, reversed"), {T(by)});
    }

    void rebuild() {
        const uint64_t started = ctx.clock().now_ms();
        rebuild_order();
        const uint64_t took = ctx.clock().now_ms() - started;
        const auto cat = ctx.store.catalog();
        LOG("grid: %s ordered: %zu of %zu titles in %llu ms (sort %s%s)", store::category_name(category_), order_.size(),
            cat->loaded() ? cat->items(category_).size() : (size_t)0, (unsigned long long)took, cat->config().sort.c_str(),
            g_search.empty() ? "" : ", searching");
    }

    void rebuild_order() {
        const auto cat = ctx.store.catalog();
        std::string keep = order_.empty() || nav_.index >= (int)order_.size() ? "" : current().url;
        order_.clear();
        order_shared_.reset();
        if (!cat->loaded()) return;
        const auto& items = cat->items(category_);
        const auto& cfg = cat->config();
        const store::ScoreFilter& sf = cfg.score_filter;
        const std::string score_view = store::score_sort(cfg.sort) == store::ScoreSort::None ? "" :
            cfg.sort + (cfg.ascending ? "a" : "d");
        const std::string score_key = score_view + "|" + std::to_string(sf.min_critic) + "," +
            std::to_string(sf.min_user) + "," + std::to_string(sf.genre) + (sf.hide_demos ? "d" : "") +
            (sf.only_rated ? "r" : "");
        if (score_key != built_score_key_) {
            if (!built_score_key_.empty()) keep.clear();
            built_score_key_ = score_key;
        }
        const std::string q = lib::lower(g_search);
        const bool scored = has_scores(category_);
        const bool only_installed = cfg.only_installed && store::install_detectable(category_);
        int after_place = 0, after_search = 0, after_scores = 0, search_elsewhere = 0;
        for (int i = 0; i < (int)items.size(); ++i) {
            const Item& it = items[i];
            if (it.other_version) continue;
            if (category_ == Category::Homebrew && cfg.homebrew_category != "All" &&
                it.details().homebrew_category != cfg.homebrew_category) continue;
            const bool found = q.empty() || lib::icontains(it.name, q) || lib::starts_with(lib::lower(it.title_id), q);
            if (!only_installed && !store::region_shown(cfg, it.region)) {
                if (!q.empty() && found) ++search_elsewhere;
                continue;
            }
            ++after_place;
            if (!found) continue;
            ++after_search;
            if (scored && !store::score_passes(it.score, cfg.score_filter)) continue;
            ++after_scores;
            if (only_installed && !store::is_installed(it)) continue;
            order_.push_back(i);
        }
        empty_reason_ = !order_.empty()                        ? Empty::None
                      : after_place == 0 && search_elsewhere == 0 ? (only_installed ? Empty::Installed : Empty::Regions)
                      : after_search == 0                        ? (search_elsewhere ? Empty::SearchElsewhere : Empty::Search)
                      : after_scores == 0                        ? Empty::Scores
                                                                 : Empty::Installed;
        const store::ScoreSort score_by = scored ? store::score_sort(cfg.sort) : store::ScoreSort::None;
        if (score_by != store::ScoreSort::None) {
            std::stable_sort(order_.begin(), order_.end(), [&](int a, int b) {
                const int va = store::score_value(items[a].score, score_by);
                const int vb = store::score_value(items[b].score, score_by);
                if ((va == 0) != (vb == 0)) return vb == 0;
                if (va != vb) return cfg.ascending ? va < vb : va > vb;
                if (items[a].score.user_n != items[b].score.user_n)
                    return items[a].score.user_n > items[b].score.user_n;
                if (!lib::iequals(items[a].name, items[b].name)) return lib::natural_less(items[a].name, items[b].name);
                return a < b;
            });
        }
        enum class By { Name, Size, Region, TitleId };
        const By by = cfg.sort == "size" ? By::Size : cfg.sort == "region" ? By::Region
                    : cfg.sort == "titleid" ? By::TitleId : By::Name;
        auto key_less = [&](int a, int b) {
            const Item& x = items[a];
            const Item& y = items[b];
            if (by == By::Size && x.size != y.size) return x.size < y.size;
            if (by == By::Region && x.region != y.region) return x.region < y.region;
            if (by == By::TitleId && x.title_id != y.title_id) return x.title_id < y.title_id;
            if (!lib::iequals(x.name, y.name)) return lib::natural_less(x.name, y.name);
            return a < b;
        };
        const bool ascending = store::score_sort(cfg.sort) != store::ScoreSort::None ? true : cfg.ascending;
        if (score_by == store::ScoreSort::None)
            std::stable_sort(order_.begin(), order_.end(), [&](int a, int b) {
                return ascending ? key_less(a, b) : key_less(b, a);
            });
        if (g_lucky) {
            uint32_t x = (g_lucky ^ ((uint32_t)category_ + 1) * 2654435761u) | 1u;
            auto pick = [&x] {
                x ^= x << 13;
                x ^= x >> 17;
                x ^= x << 5;
                return x;
            };
            const int n = std::min<int>(kLuckyCount, (int)order_.size());
            for (int i = 0; i < n; ++i)
                std::swap(order_[i], order_[i + (int)(pick() % (uint32_t)(order_.size() - i))]);
            order_.resize(n);
            if (built_lucky_ != g_lucky) keep.clear();
        }
        built_lucky_ = g_lucky;
        nav_.index = 0;
        for (int i = 0; i < (int)order_.size(); ++i)
            if (items[order_[i]].url == keep) nav_.index = i;
        nav_.top_row = std::max(0, nav_.index / cols() - 1);
        nav_.clamp((int)order_.size(), cols(), rows());
        built_at_ = ctx.clock().now_ms();
        built_key_ = order_key();
    }

    std::string order_key() const {
        const auto cat = ctx.store.catalog();
        const auto& cfg = cat->config();
        std::string key = std::to_string((uintptr_t)cat.get()) + "|" + (cat->loaded() ? "1" : "0") + "|" +
                          std::to_string(cat->items(category_).size()) + "|" + g_search + "|" + cfg.sort + "|" +
                          (cfg.ascending ? "a" : "d") + "|" + cfg.homebrew_category + "|";
        for (const auto& r : cfg.regions) key += r + ",";
        const store::ScoreFilter& f = cfg.score_filter;
        key += "|" + std::to_string(f.min_critic) + "," + std::to_string(f.min_user) + "," + std::to_string(f.genre) +
               (f.hide_demos ? "d" : "") + (f.only_rated ? "r" : "");
        if (cfg.only_installed) key += "|i" + std::to_string(store::installed_generation());
        if (g_lucky) key += "|l" + std::to_string(g_lucky);
        return key;
    }

    static constexpr int kListPitch = 58;
    bool boxed() const { return style().classic || style().cases; }
    int cols() const { return arcade() ? 1 : grid().cols; }
    int rows() const { return arcade() ? ctx.metrics.arcade_rows : grid().rows; }

    struct Grid { int cols, rows, box_w, box_h, col_pitch, row_pitch, x, right; };
    int grid_clip_bottom() const {
        const Metrics& m = ctx.metrics;
        return style().layout == StoreLayout::Dense ? m.strip_top - 4 : m.footer_top - 8;
    }
    int square_row_pitch() const {
        const Style& st = style();
        return st.classic ? st.row_pitch : fit_grid(ctx.metrics.content_w, ctx.metrics.grid_columns(st.cols)).row_pitch;
    }
    void note_covers_shown(const std::vector<Item>& items, int first, int last, uint64_t now) {
        if (nav_.index != settle_index_) {
            settle_index_ = nav_.index;
            settle_since_ = now;
            settle_seen_missing_ = 0;
            settling_ = true;
        }
        if (settling_) {
            int missing = 0;
            for (int i = first; i < last; ++i) {
                const std::string art = store::cover_source(items[order_[i]]);
                if (!art.empty() && gfx::image_state(art) == gfx::ImageState::Loading) ++missing;
            }
            settle_seen_missing_ = std::max(settle_seen_missing_, missing);
            if (missing == 0) {
                settling_ = false;
                const uint64_t took = now - settle_since_;
                ++settle_moves_;
                if (settle_seen_missing_ > 0) {
                    ++settle_lagged_;
                    settle_sum_ms_ += took;
                    settle_max_ms_ = std::max(settle_max_ms_, took);
                    settle_missing_sum_ += settle_seen_missing_;
                }
            }
        }
        if (now - settle_logged_ >= 20000) {
            if (settle_moves_ > 0)
                LOGD("grid: covers after a move: %d moves, %d showed placeholders (avg %.1f covers), all shown after "
                     "avg/max %.0f/%llu ms of those",
                     settle_moves_, settle_lagged_,
                     settle_lagged_ ? (double)settle_missing_sum_ / settle_lagged_ : 0.0,
                     settle_lagged_ ? (double)settle_sum_ms_ / settle_lagged_ : 0.0,
                     (unsigned long long)settle_max_ms_);
            settle_logged_ = now;
            settle_moves_ = settle_lagged_ = settle_missing_sum_ = 0;
            settle_sum_ms_ = settle_max_ms_ = 0;
        }
    }

    static int preload_covers(int w, int h) {
        const float d = gfx::render_scale();
        const size_t cover_bytes = (size_t)std::max(1.f, w * d) * (size_t)std::max(1.f, h * d) * 4;
        return (int)std::min<size_t>(kPreloadBytes / cover_bytes, (size_t)gfx::kMaxPrefetch);
    }

    Grid grid() const {
        const Style& st = style();
        const Metrics& m = ctx.metrics;
        Grid g{st.cols, st.rows, st.box_w, 0, st.col_pitch, st.row_pitch, m.margin_x, m.right};
        if (st.classic) {
            g.box_h = box_height(g.box_w);
            return g;
        }
        const GridFit fit = fit_grid(m.content_w, m.grid_columns(st.cols));
        g.cols = fit.cols;
        g.box_w = fit.box_w;
        g.col_pitch = fit.col_pitch;
        g.row_pitch = fit.row_pitch;
        const int below = g.row_pitch - g.box_w;
        const int room = grid_clip_bottom() - m.grid_y + 20;
        if (st.cases) {
            const int gap = g.col_pitch - g.box_w;
            int w = g.box_w;
            while (w > 60 && g.rows * (box_height(w) + below) > room) --w;
            g.box_w = w;
            g.box_h = box_height(w);
            g.col_pitch = w + gap;
            g.row_pitch = g.box_h + below;
            const int width = g.cols * g.col_pitch - gap;
            g.x = m.margin_x + std::max(0, (m.content_w - width) / 2);
            g.right = g.x + width;
            return g;
        }
        const int aspect = cover_aspect(category_);
        g.box_h = g.box_w * aspect / 1000;
        g.row_pitch = g.box_h + below;
        while (g.rows > 1 && g.rows * g.row_pitch > room) --g.rows;
        return g;
    }

    void draw_arcade_list(Canvas& c, const std::vector<Item>& items, const std::vector<store::Job>& jobs) {
        const Theme& t = theme();
        const Metrics& m = ctx.metrics;
        const int rows = m.arcade_rows;
        const int x = m.margin_x, w = m.arcade_panel_x - 40 - m.margin_x, y0 = m.list_y - 12, h = rows * kListPitch + 28;
        c.fill({x, y0, w, h}, gfx::rgb(0x000000));
        c.stroke_rounded({x, y0, w, h}, 0, 4, t.divider);
        c.stroke_rounded({x + 8, y0 + 8, w - 16, h - 16}, 0, 2, t.accent);
        const int first = nav_.top_row, last = std::min((int)order_.size(), first + rows);
        const int line = gfx::font_metrics(Face::Pixel, 24).line_height;
        const int small = gfx::font_metrics(Face::Pixel, 16).line_height;
        for (int i = first; i < last; ++i) {
            const Item& it = items[order_[i]];
            const bool on = i == nav_.index;
            const Rect row{x + 14, y0 + 14 + (i - first) * kListPitch, w - 28, kListPitch - 4};
            ctx.app.add_target(row, i);
            if (on) c.fill(row, t.accent);
            const int ty = row.y + (row.h - line) / 2;
            if (on && blink_on(ctx.clock().now_ms())) gfx::draw_text(c, Face::Pixel, 24, row.x + 12, ty, ">", t.focus);
            char number[16];
            snprintf(number, sizeof number, "%03d", i + 1);
            gfx::draw_text(c, Face::Pixel, 24, row.x + 48, ty, number, on ? t.focus : t.faint);
            const StatusInfo s = full_status(ctx, it, jobs);
            std::string right = size_text(it.size);
            if (s.status == Status::Downloading) right = std::to_string((int)lround(s.progress * 100)) + "%";
            else if (s.status != Status::None) right = status_label(s.status);
            right = gfx::capitals(right);
            const int rw = gfx::text_width(Face::Pixel, 16, right);
            gfx::draw_text(c, Face::Pixel, 16, row.right() - 16 - rw, row.y + (row.h - small) / 2, right,
                           on ? t.accent_text : s.status != Status::None ? status_color(s.status) : t.muted);
            const std::string name = gfx::capitals(it.name);
            draw_ticker(c, Face::Pixel, 24, row.x + 144, ty, row.w - 144 - rw - 64, name, on ? t.accent_text : t.text, on);
        }
        draw_scrollbar(c, {m.arcade_panel_x - 22, y0, 6, h}, nav_.top_row, rows, (int)order_.size());
    }

    void draw_score_chip(Canvas& c, const Rect& r, const Item& it, int top) {
        const auto& cfg = ctx.store.catalog()->config();
        if (!cfg.score_chips || !has_scores(it.category)) return;
        const store::ScoreSort by = store::score_sort(cfg.sort) == store::ScoreSort::User || !it.score.critic
                                        ? store::ScoreSort::User : store::ScoreSort::Critic;
        const int v = store::score_value(it.score, by);
        if (v <= 0) return;
        const int px = std::max(18, r.w / 12);
        Color bg = score_color(v);
        if (by == store::ScoreSort::Critic && (it.score.flags & store::Score::kOtherPlatform)) bg = gfx::with_alpha(bg, 150);
        draw_chip(c, r.x + 12, top, std::to_string(v), gfx::rgb(0x101010), bg, px);
    }

    void draw_region_chip(Canvas& c, const Rect& r, const Item& it, int bottom) {
        const auto& cfg = ctx.store.catalog()->config();
        if (cfg.regions.size() < 2 && !(cfg.only_installed && store::install_detectable(category_))) return;
        const std::string region = store::region_label(it.region);
        const char* text = region == "USA" ? "US" : region == "EUR" ? "EU" : region == "JAP" ? "JP"
                         : region == "ASIA" ? "ASIA" : nullptr;
        if (!text) return;
        const int px = std::max(16, r.w / 14);
        draw_chip(c, r.x + 12, bottom - (px * 3 / 2 + 4), text, gfx::rgb(0xFFFFFF), gfx::with_alpha(gfx::rgb(0x101010), 190), px);
    }

    void draw_tile(Canvas& c, const Rect& r, const Item& it, const StatusInfo& s, bool focused, int art_box_w) {
        const Theme& t = theme();
        if (!boxed()) {
            draw_cover_tile(c, r, it, s, focused, art_box_w);
            return;
        }
        if (focused) {
            const int radius = std::max(4, r.w / 28);
            c.fill_rounded_except({r.x - 14, r.y - 14, r.w + 28, r.h + 28}, 20, gfx::with_alpha(t.accent, 50),
                                  {r.x + radius, r.y + radius, r.w - 2 * radius, r.h - 2 * radius});
            c.stroke_rounded({r.x - 7, r.y - 7, r.w + 14, r.h + 14}, 12, 4, t.focus);
        }
        if (c.gpu()) c.flush();
        draw_game_box(c, r, store::cover_source(it), it.name, box_style(ctx, it), !focused, box_tag(it), art_box_w);
        draw_badge(c, r.right() - 14, r.y + 14 + r.w * 135 / 1000, 14, s.status);
        if (s.status == Status::Downloading || s.status == Status::Queued)
            draw_progress(c, {r.x + 10, r.bottom() - 18, r.w - 20, 8}, s.progress);
        if (c.gpu()) c.flush();
        draw_score_chip(c, r, it, r.y + r.w * 135 / 1000 + 10);
        draw_region_chip(c, r, it, r.bottom() - (s.status == Status::Downloading || s.status == Status::Queued ? 26 : 12));
        if (c.gpu()) c.flush();
        const int px = focused ? 24 : 22;
        const Face face = focused ? Face::SansBold : Face::SansSemiBold;
        const int ty = r.bottom() + (focused ? 14 : 12);
        const int pitch = grid().col_pitch;
        const int grid_x = grid().x;
        const int lx = std::max(r.x, grid_x + ((r.x + r.w / 2 - grid_x) / pitch) * pitch - 6);
        const int lw = std::min(pitch - 14, ctx.metrics.safe.right() - lx);
        draw_ticker(c, face, px, lx, ty, lw, it.name, focused ? t.text : t.muted, focused);
    }

    void draw_cover_tile(Canvas& c, const Rect& r, const Item& it, const StatusInfo& s, bool focused, int art_w) {
        const Theme& t = theme();
        const Style& st = style();
        const bool on_art = focused && st.title_on_art;
        if (c.gpu()) c.flush();
        const BoxStyle platform = box_style(ctx, it);
        draw_cover(c, r, store::cover_source(it), it.name, art_w, on_art ? 220 : 0, false, &platform);
        if (c.gpu()) c.flush();
        if (focused) {
            const int out = st.ring + st.ring_gap;
            const Rect inner{r.x - out, r.y - out, r.w + 2 * out, r.h + 2 * out};
            for (int spread = 21, step = 1; spread >= 3; spread -= 3, ++step)
                c.stroke_rounded({inner.x - spread, inner.y - spread, inner.w + 2 * spread, inner.h + 2 * spread},
                                 st.cover_radius > 0 ? st.cover_radius + out + spread : 0, 3,
                                 gfx::with_alpha(theme().focus, (uint8_t)(9 * step)));
            draw_focus_ring(c, r, st.cover_radius);
        }
        draw_badge(c, r.right() - 24, r.y + 24, 14, s.status);
        if (c.gpu()) c.flush();
        draw_score_chip(c, r, it, r.y + 12);
        if (!on_art)
            draw_region_chip(c, r, it, r.bottom() - (s.status == Status::Downloading || s.status == Status::Queued ? 28 : 12));
        if (s.status == Status::Downloading || s.status == Status::Queued)
            draw_progress(c, {r.x + 12, r.bottom() - (on_art ? 16 : 20), r.w - 24, 6}, s.progress);
        if (on_art) {
            if (c.gpu()) c.flush();
            const int pad = 18;
            draw_ticker(c, Face::SansSemiBold, 26, r.x + pad, r.bottom() - 84, r.w - 2 * pad, it.name, t.text, true);
            draw_meta_line(c, Face::Sans, 22, r.x + pad, r.bottom() - 46, r.w - 2 * pad,
                           {{score_short(it), score_short_color(it)}, {size_text(it.size)}});
            return;
        }
        if (!st.captions) return;
        if (c.gpu()) c.flush();
        const int out = focused ? st.ring + st.ring_gap : 0;
        const int px = focused ? 24 : 22;
        const Face face = focused ? Face::SansSemiBold : Face::Sans;
        const int pitch = grid().col_pitch;
        const int grid_x = grid().x;
        const int lx = std::max(r.x, grid_x + ((r.x + r.w / 2 - grid_x) / pitch) * pitch);
        const int lw = std::min(pitch - 20, ctx.metrics.safe.right() - lx);
        draw_ticker(c, face, px, lx, r.bottom() + 10 + out, lw, it.name, focused ? t.text : t.muted, focused);
    }

    void draw_hero(Canvas& c, const Item& it, const StatusInfo& s) {
        const Theme& t = theme();
        const Metrics& m = ctx.metrics;
        const int x = m.margin_x, w = std::min(1100, m.content_w);
        int y = m.content_top + 18;
        std::string eyebrow = T(store::category_name(category_));
        eyebrow += "  \xC2\xB7  " + titles_text(order_.size());
        if (!g_search.empty()) eyebrow += "  \xC2\xB7  " + Tf("Search: {1}", {g_search});
        gfx::draw_text(c, Face::SansSemiBold, 24, x, y, gfx::ellipsize(Face::SansSemiBold, 24, eyebrow, w), t.accent);
        const std::string sort = sort_label();
        gfx::draw_text(c, Face::Sans, m.small_px, m.right - gfx::text_width(Face::Sans, m.small_px, sort), y, sort, t.faint);
        y += 46;
        y += gfx::draw_wrapped(c, Face::SansBold, 64, x, y, w, it.name, t.text, 2) + 14;
        const std::string& release_date = it.details().release_date;
        std::string year = release_date.size() >= 4 ? release_date.substr(0, 4) : "";
        if (year.empty() && has_scores(it.category) && it.score.year) year = std::to_string(it.score.year);
        draw_meta_line(c, Face::Sans, 26, x, y, w,
                       {{it.region}, {size_text(it.size)}, {year}, {score_short(it), score_short_color(it)},
                        {s.status != Status::None ? status_label(s.status) : "", status_color(s.status)}});
        y += 52;
        if (!it.details().description.empty()) {
            y += gfx::draw_wrapped(c, Face::Sans, 26, x, y, std::min(1000, w), it.details().description, t.text, 2) + 18;
        }
        const int gw = draw_button_glyph(c, kCross, x, y + 22, 36);
        gfx::draw_text(c, Face::SansSemiBold, 26, x + gw + 14, y + 22 - gfx::font_metrics(Face::SansSemiBold, 26).line_height / 2,
                       action_text(ctx, it, s), t.text);
    }

    void draw_strip(Canvas& c, const Item& it, const StatusInfo& s) {
        const Theme& t = theme();
        const Metrics& m = ctx.metrics;
        const int top = m.strip_top;
        c.fill({0, top, c.width(), m.footer_top - 12 - top}, t.surface);
        c.fill({0, top, c.width(), 1}, t.divider);
        if (c.gpu()) c.flush();
        const int line = gfx::font_metrics(Face::SansBold, 28).line_height;
        const int y = top + (m.footer_top - 12 - top - line) / 2;
        const int name_max = std::min(820, m.content_w / 2);
        const int name_w = std::min(name_max, gfx::text_width(Face::SansBold, 28, it.name));
        draw_ticker(c, Face::SansBold, 28, m.margin_x, y, name_max, it.name, t.text, true);
        const int mx = m.margin_x + name_w + 28;
        draw_meta_line(c, Face::Sans, 24, mx, y + 4, m.right - mx,
                       {{it.title_id}, {size_text(it.size)}, {it.region}, {score_short(it), t.accent},
                        {s.status != Status::None ? status_label(s.status) : "", status_color(s.status)}});
    }

    BackdropPanel panel_box() const {
        const Metrics& m = ctx.metrics;
        return {{m.arcade_panel_x, m.list_y - 40, m.right - m.arcade_panel_x, m.footer_top - 24 - (m.list_y - 40)}, 22,
                gfx::with_alpha(theme().surface, 205)};
    }

    void draw_panel_for(Canvas& c, const Item& it, const StatusInfo& s) {
        const Theme& t = theme();
        const BackdropPanel box_of_panel = panel_box();
        const Rect panel = box_of_panel.r;
        if (!panel_baked_) c.fill_rounded(panel, box_of_panel.radius, box_of_panel.color);
        const Metrics& m = ctx.metrics;
        const int bw = m.arcade_box_w, bh = box_height(bw);
        const Rect box{panel.x + (panel.w - bw) / 2, panel.y + 34, bw, bh};
        const std::string cover = store::cover_source(it);
        draw_game_box(c, box, cover, it.name, box_style(ctx, it), true, box_tag(it));
        gfx::image_urgent(cover);
        draw_badge(c, box.right() - 18, box.y + 18 + bw * 135 / 1000, 18, s.status);
        int y = box.bottom() + 26;
        const int tx = panel.x + 34, tw = panel.w - 68;
        const int ay = panel.bottom() - 62;
        const auto fits = [&y, ay](int h) { return y + h <= ay - 4; };
        y += gfx::draw_wrapped(c, Face::SansBold, 32, tx, y, tw, it.name, t.text, 2) + 12;
        if (fits(40)) {
            int cx = tx;
            const Color chip_bg = gfx::with_alpha(t.text, 30);
            cx += draw_chip(c, cx, y, it.region, t.text, chip_bg) + 10;
            const std::string v = version_text(it);
            if (!v.empty()) cx += draw_chip(c, cx, y, v, t.text, chip_bg) + 10;
            cx += draw_chip(c, cx, y, size_text(it.size), t.text, chip_bg) + 10;
            y += 50;
        }
        std::string line = it.title_id;
        if (!it.min_fw.empty() && it.min_fw != "?.??") line += "  \xC2\xB7  FW " + it.min_fw + "+";
        if (fits(30)) {
            gfx::draw_text(c, Face::Sans, m.small_px, tx, y, line, t.muted);
            y += 36;
        }
        std::string date = it.category == Category::Homebrew ? it.details().latest_release_date : it.details().release_date;
        if (date.empty() && it.category != Category::Homebrew) {
            lib::Json info;
            if (store::peek_game_metadata(it, info)) date = store::game_date(info["release_date"].str());
        }
        if (!date.empty() && fits(30)) {
            gfx::draw_text(c, Face::Sans, m.small_px, tx, y,
                Tf(it.category == Category::Homebrew ? N_("Latest release {1}") : N_("Released {1}"), {date}), t.faint);
            y += 36;
        }
        y += 8;
        if (s.status != Status::None && fits(30)) {
            std::string label = status_label(s.status);
            if (s.status == Status::Downloading) label += " " + std::to_string((int)lround(s.progress * 100)) + "%";
            c.fill_circle(tx + 8, y + 15, 7, status_color(s.status));
            gfx::draw_text(c, Face::SansSemiBold, m.small_px, tx + 26, y, label, status_color(s.status));
            y += 40;
        }
        if (it.category == Category::Homebrew) {
            const int lines = std::min(4, std::max(0, (panel.bottom() - 110 - y) / 30));
            if (lines > 0 && !it.details().description.empty())
                y += gfx::draw_wrapped(c, Face::Sans, 24, tx, y, tw, it.details().description, t.muted, lines) + 12;
            if (!it.details().developer.empty() && y + 30 < panel.bottom() - 70)
                gfx::draw_text(c, Face::Sans, 22, tx, y,
                    gfx::ellipsize(Face::Sans, 22, it.details().developer, tw), t.faint);
        }
        const std::string action = action_text(ctx, it, s);
        const int gw = draw_button_glyph(c, kCross, tx, ay + 18, 34);
        gfx::draw_text(c, Face::Sans, m.small_px, tx + gw + 14, ay + 18 - gfx::font_metrics(Face::Sans, m.small_px).line_height / 2,
                       gfx::ellipsize(Face::Sans, m.small_px, action, tw - gw - 14), t.muted);
    }

    int tab_;
    Category category_;
    std::vector<int> order_;
    std::shared_ptr<const std::vector<int>> order_shared_;
    GridNav nav_;
    float scroll_ = 0, scroll_target_ = 0;
    uint64_t last_draw_ms_ = 0, target_since_ = 0;
    int zoom_index_ = -1, zoom_prev_ = -1;
    bool moved_down_ = true;
    int settle_index_ = -1, settle_seen_missing_ = 0, settle_moves_ = 0, settle_lagged_ = 0, settle_missing_sum_ = 0;
    bool settling_ = false;
    uint64_t settle_since_ = 0, settle_logged_ = 0, settle_sum_ms_ = 0, settle_max_ms_ = 0;
    float zoom_prev_from_ = 0;
    uint64_t zoom_since_ = 0;
    uint64_t last_move_ms_ = 0;
    enum class Empty { None, Regions, Installed, Search, SearchElsewhere, Scores };
    Empty empty_reason_ = Empty::None;
    uint64_t passing_until_ = 0;
    bool drew_passing_ = false;
    bool moving_ = false;
    Backdrop backdrop_;
    bool panel_baked_ = false;
    uint64_t built_at_ = 0;
    std::string built_key_;
    std::string built_score_key_;
    uint32_t built_lucky_ = 0;
};

}

namespace detail {
std::unique_ptr<Screen> make_store_screen(const Context& ctx, int tab, Category category) {
    return std::make_unique<StoreScreen>(ctx, tab, category);
}
}

}
