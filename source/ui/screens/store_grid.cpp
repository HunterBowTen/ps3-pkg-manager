#include "ui/screens/common.h"
#include "core/i18n.h"
#include "ui/screens/backdrop.h"
#include "ui/sound.h"
#include "pal/services.h"

#include <unordered_map>

namespace ui {
using namespace detail;

namespace {

// A tab whose list is not set up yet: how to add one, with the real key, folder and file names.
void draw_setup_help(gfx::Canvas& c, const Context& ctx, const gfx::Rect& area, Category category) {
    const Theme& t = theme();
    const Metrics& m = ctx.metrics;
    const std::string name = T(store::category_name(category));
    struct Para {
        std::string text;
        bool box;
    };
    std::vector<Para> paras;
    paras.push_back({Tf("PKG Manager comes without game lists. Add your {1} list in one of these ways:", {name}), false});
    paras.push_back({Tf("1. Settings > Content sources > {1}: enter the address of a list (.tsv, .txt or .json).", {name}), false});
    paras.push_back({T("2. A config.json file in the data folder, with the address under PREFERENCES > CONTENT_URLS:"), false});
    paras.push_back({std::string("{\"PREFERENCES\": {\"CONTENT_URLS\": {\"") + store::category_config_key(category) +
                         "\": \"https://example.com/list.tsv\"}}}",
                     true});
    if (const char* pkgi = store::category_pkgi_file(category))
        paras.push_back({Tf("3. A list file in the data folder's ContentJSONs folder, named {1} (or {2}).",
                            {store::category_file(category), pkgi}),
                         false});
    else
        paras.push_back({Tf("3. A list file in the data folder's ContentJSONs folder, named {1}.", {store::category_file(category)}),
                         false});
    paras.push_back({T("The data folder:"), false});
    std::string folder = ctx.storage().data_root();
#ifdef _WIN32
    for (char& ch : folder)
        if (ch == '/') ch = '\\';
#endif
    paras.push_back({folder, true});
    std::string last = T("Quit PKG Manager before you edit config.json or copy a list file, then start it again.");
    if (category != Category::Games)
        last = Tf("{1} titles also come from the {2} list when it has them.", {name, T(store::category_name(Category::Games))}) +
               " " + last;
    paras.push_back({last, false});

    const int px = m.small_px;
    const int width = std::min(area.w, 1100);
    const int x = area.x + (area.w - width) / 2;
    const int line_h = gfx::font_metrics(Face::Sans, px).line_height + 2;
    std::vector<std::vector<std::string>> lines;
    int height = 56;
    for (const Para& p : paras) {
        lines.push_back(gfx::wrap_text(p.box ? Face::SansSemiBold : Face::Sans, px, p.text, p.box ? width - 28 : width));
        height += (int)lines.back().size() * line_h + (p.box ? 22 : 10);
    }
    int y = area.y + std::max(0, (area.h - height) / 2);
    gfx::draw_text(c, Face::SansBold, m.head_px * 3 / 4, x, y, Tf("No {1} list yet", {name}), t.text);
    y += 56;
    for (size_t i = 0; i < paras.size(); ++i) {
        const bool box = paras[i].box;
        if (box) {
            c.fill_rounded({x, y - 2, width, (int)lines[i].size() * line_h + 12}, 8, t.surface_hi);
            y += 4;
        }
        for (const std::string& line : lines[i]) {
            if (box) gfx::draw_text(c, Face::SansSemiBold, px, x + 14, y, line, t.text);
            else gfx::draw_text(c, Face::Sans, px, x, y, line, i == 0 ? t.text : t.muted);
            y += line_h;
        }
        y += box ? 18 : 10;
    }
}

std::string action_text(const Context& ctx, const Item& it, const StatusInfo& s) {
    if (needs_real_ps3(ctx, it) && s.status == Status::None) return T("Open \xC2\xB7 needs a real PS3");
    switch (s.status) {
        case Status::Installed: return T("Open \xC2\xB7 installed, launch it");
        case Status::UpdateAvailable: return T("Open \xC2\xB7 update available");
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
        default:
            return it.size ? Tf("Open \xC2\xB7 download ({1})", {size_text(it.size)}) : T("Open \xC2\xB7 download");
    }
}

constexpr uint64_t kZoomMs = 180;
constexpr float kScrollMs = 70;
constexpr uint64_t kGlideGapMs = 250;
constexpr size_t kPreloadBytes = 12u * 1024 * 1024;
constexpr int kAheadPerBehind = 3;
constexpr size_t kCoverSourcesKept = 2048;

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
    bool moving() const override { return moving_ || drew_passing_; }

    std::vector<Hint> hints() const override {
        std::vector<Hint> h = {{kCircle, clear_label()}, {kTriangle, N_("Sort & filter")}, {kSquare, N_("Search")}};
        if (!has_current()) return h;
        h.push_back({kCross, N_("Open"), true, true});
        const Status s = full_status(ctx, current(), ctx.store.downloads().snapshot()).status;
        if (s == Status::Downloaded) h.push_back({kStart, install_label(ctx), true});
        else if (s == Status::Partial) h.push_back({kStart, N_("Continue download"), true});
        else if (s == Status::None) h.push_back({kStart, N_("Download"), true});
        else if (s == Status::UpdateAvailable) h.push_back({kStart, N_("Download update"), true});
        else if (s == Status::Paused) h.push_back({kStart, N_("Resume"), true});
        return h;
    }

    FooterNote footer_note() const override { return free_space_note(ctx, has_current() ? &current() : nullptr); }

    void resumed() override {
        forget_file_states();
        store::refresh_installed();
        if (order_key() != built_key_) rebuild();
    }

    void update(const Input& in) override {
        if (stale()) rebuild();
        if (in.press(kCircle) && narrowed()) {
            sound(Sfx::Back);
            clear_search();
            return;
        }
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
            std::vector<KeyboardExtra> extras;
            if (narrowed()) extras.push_back({N_("Clear search"), [](const std::string&) {
                                                  g_search.clear();
                                                  g_lucky = 0;
                                              }});
            extras.push_back({N_("I'm feeling lucky"), [&ctx = ctx](const std::string& text) {
                                  g_search = lib::trim(text);
                                  g_lucky = (uint32_t)ctx.clock().now_ms() * 2654435761u | 1u;
                              }});
            open_keyboard(ctx, N_("Search by name or title ID"), g_search, KeyboardKind::Text,
                          [](const std::string& text) {
                              g_search = lib::trim(text);
                              g_lucky = 0;
                          },
                          std::move(extras));
            return;
        }
        if (order_.empty()) return;
        nav_.update(in, (int)order_.size(), cols(), rows());
        remember_selection();
        if (in.press(kCross)) ctx.app.push(make_details_screen(ctx, current()));
        else if (in.press(kStart)) {
            const Item& it = current();
            const Status s = full_status(ctx, it, ctx.store.downloads().snapshot()).status;
            if (s == Status::Downloaded) run_install(ctx, store::package_path(it), it);
            else if (s == Status::None || s == Status::Partial || s == Status::UpdateAvailable) get_item_direct(ctx, it);
            else if (s == Status::Paused) {
                std::string problem;
                ctx.app.toast(ctx.store.downloads().resume(it.url, &problem) ? Tf("Resuming {1}", {it.name}) : T(problem));
            } else if (s == Status::Installed)
                ctx.app.toast(Tf("{1} is already installed.", {it.name}));
        }
    }

    std::string subject() const override { return has_current() ? current().name : ""; }

    bool point_at(int id) override {
        if (id < 0 || id >= (int)order_.size()) return false;
        nav_.index = id;
        nav_.clamp((int)order_.size(), cols(), rows());
        remember_selection();
        return true;
    }

    void draw(Canvas& c) override {
        if (stale()) rebuild();
        const Theme& t = theme();
        forget_stale_covers();
        const uint64_t drawn_at = ctx.clock().now_ms();
        if (nav_.index != zoom_index_ && zoom_index_ >= 0 && drawn_at - last_move_ms_ < kZoomMs + 60)
            passing_until_ = drawn_at + kGlideGapMs;
        const bool passing = drawn_at < passing_until_;
        drew_passing_ = passing;
        const CoversPassing covers_passing(passing);
        const auto cat = ctx.store.catalog();
        const Style& st = style();
        {
            gfx::draw_stats::SectionScope timed_backdrop(gfx::draw_stats::kSecBackdrop);
            backdrop_.draw(ctx, c, order_.empty() ? "" : cover_of(current()), st.classic ? 0 : st.grid_backdrop ? 1 : -1);
        }
        const bool hero = st.layout == StoreLayout::Hero;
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
            if (st.classic) x += draw_chip(c, x, y0 + 8, search, t.accent_text, t.accent) + 12;
            else x += gfx::draw_text(c, Face::SansSemiBold, m.small_px, x, y0 + 14, search, t.text) + 20;
        }
        if (narrowed()) {
            const int cy = y0 + 14 + gfx::font_metrics(Face::Sans, m.small_px).line_height / 2;
            x += draw_button_glyph(c, kCircle, x, cy, 26) + 8;
            x += gfx::draw_text(c, Face::Sans, m.small_px, x, y0 + 14, T("Clear"), t.muted) + 20;
        }
        const std::string sort = sort_label();
        const int sort_x = grid_right - gfx::text_width(Face::Sans, m.small_px, sort);
        for (const std::string& label : filter_labels_) {
            if (x + chip_width(label) > sort_x - 24) break;
            x += draw_chip(c, x, y0 + 8, label, t.text, t.surface_hi) + 10;
        }
        gfx::draw_text(c, Face::Sans, m.small_px, sort_x, y0 + 14, sort, t.faint);
        }

        if (cat->items(category_).empty()) {
            draw_setup_help(c, ctx, {grid_x, m.list_y, grid_right - grid_x, m.footer_top - m.list_y}, category_);
            return;
        }
        if (order_.empty()) {
            std::string why;
            switch (empty_reason_) {
                case Empty::Search: why = Tf("No title's name contains \"{1}\", and no title ID starts with it.", {g_search}); break;
                case Empty::SearchElsewhere:
                    why = Tf("Titles match \"{1}\" only in regions turned off in Sort & filter.", {g_search});
                    break;
                case Empty::Scores: why = T("No title here passes the score filters in Sort & filter."); break;
                case Empty::Installed: why = T("Nothing here is installed. Installed is chosen in Sort & filter."); break;
                case Empty::NotInstalled: why = T("Everything here is installed. Not installed is chosen in Sort & filter."); break;
                default: why = T("No titles here in the regions chosen in Sort & filter."); break;
            }
            draw_message(c, m, {grid_x, m.list_y, grid_right - grid_x, 2 * square_row_pitch()}, N_("Nothing matches"), why);
            return;
        }

        const auto jobs = ctx.store.downloads().snapshot();
        const auto& items = cat->items(category_);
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
                ahead_rows_ = std::min(ahead_rows_ + 1, 1000);
                const int most = preload_covers(cover_w, cover_h);
                const int budget = std::min(most, ahead_rows_ * n_cols);
                if (budget < most && (last_row + ahead_rows_ < total_rows || first_row - ahead_rows_ > 0)) lib::request_redraw();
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
                    const std::string& art = cover_of(items[order_[i]]);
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
        if (!covers_timed_ && lib::log_debug() && last > first) {
            int waiting = 0, with_art = 0;
            for (int i = first; i < last; ++i) {
                const std::string& art = cover_of(items[order_[i]]);
                if (art.empty()) continue;
                ++with_art;
                if (gfx::image_state(art) == gfx::ImageState::Loading) ++waiting;
            }
            if (!covers_seen_) {
                covers_seen_ = true;
                covers_waited_ = waiting;
            }
            if (waiting == 0) {
                covers_timed_ = true;
                LOGD("grid: %s covers on screen %llu ms after opening (%d of %d had to load)",
                     store::category_name(category_), (unsigned long long)(now - built_at_), covers_waited_, with_art);
            }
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
        if (!passing) gfx::image_urgent(cover_of(current()));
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

    bool stale() const { return ctx.store.catalog()->generation() != built_generation_; }

    bool has_current() const {
        if (order_.empty() || stale() || nav_.index < 0 || nav_.index >= (int)order_.size()) return false;
        return order_[nav_.index] >= 0 && (size_t)order_[nav_.index] < ctx.store.catalog()->items(category_).size();
    }

    void remember_selection() {
        if (nav_.index == selected_index_) return;
        selected_index_ = nav_.index;
        selected_url_ = has_current() ? current().url : "";
    }

    float zoom_of(int i, uint64_t now) const {
        const float t = std::min(1.f, (float)(now - zoom_since_) / kZoomMs);
        const float e = 1.f - (1.f - t) * (1.f - t) * (1.f - t);
        if (i == zoom_index_) return style().focus_zoom * e;
        if (i == zoom_prev_) return zoom_prev_from_ * (1.f - e);
        return 0.f;
    }

    bool homebrew_store_sort() const {
        const auto s = store::score_sort(ctx.store.catalog()->config().sort);
        return category_ == Category::Homebrew && (s == store::ScoreSort::Popularity || s == store::ScoreSort::Year);
    }

    static bool narrowed() { return !g_search.empty() || g_lucky; }

    static const char* clear_label() {
        if (!g_search.empty()) return N_("Clear search");
        if (g_lucky) return N_("Show all titles");
        return N_("Quit");
    }

    void clear_search() {
        g_search.clear();
        g_lucky = 0;
        rebuild();
    }

    std::string sort_label() const {
        if (g_lucky) return Tn((int)order_.size(), "{1} random title", "{1} random titles", {std::to_string(order_.size())});
        return T(sort_choice_label(sort_choice(ctx.store.catalog()->config(), sort_choices(category_))));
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

    struct Ordered {
        std::string key;
        std::vector<int> order;
        int reason = 0;
    };

    static Ordered& ordered(Category c) {
        static Ordered kept[(int)Category::Count];
        return kept[(int)c];
    }

    void place(const std::string& keep) {
        const auto cat = ctx.store.catalog();
        const auto& items = cat->items(category_);
        built_lucky_ = g_lucky;
        ahead_rows_ = 0;
        nav_.index = 0;
        for (int i = 0; i < (int)order_.size(); ++i)
            if (!keep.empty() && items[order_[i]].url == keep) nav_.index = i;
        nav_.top_row = std::max(0, nav_.index / cols() - 1);
        nav_.clamp((int)order_.size(), cols(), rows());
        selected_index_ = -1;
        remember_selection();
        built_at_ = ctx.clock().now_ms();
        built_key_ = order_key();
        filter_labels_ = active_filter_labels(cat->config(), category_);
    }

    void rebuild_order() {
        const auto cat = ctx.store.catalog();
        std::string keep = has_current() ? current().url : selected_url_;
        built_generation_ = cat->generation();
        order_.clear();
        order_shared_.reset();
        if (!cat->loaded()) return;
        const auto& items = cat->items(category_);
        const auto& cfg = cat->config();
        Ordered& saved = ordered(category_);
        const std::string key = order_key();
        if (saved.key == key) {
            order_ = saved.order;
            empty_reason_ = (Empty)saved.reason;
            const store::ScoreFilter& f = cfg.score_filter;
            built_score_key_ = (store::score_sort(cfg.sort) == store::ScoreSort::None ? "" : cfg.sort + (cfg.ascending ? "a" : "d")) +
                               "|" + std::to_string(f.min_score) + "," + std::to_string(f.genre) +
                               (f.only_rated ? "r" : "");
            place(keep);
            return;
        }
        const store::ScoreFilter& sf = cfg.score_filter;
        const std::string score_view = store::score_sort(cfg.sort) == store::ScoreSort::None ? "" :
            cfg.sort + (cfg.ascending ? "a" : "d");
        const std::string score_key = score_view + "|" + std::to_string(sf.min_score) + "," + std::to_string(sf.genre) +
            (sf.only_rated ? "r" : "");
        if (score_key != built_score_key_) {
            if (!built_score_key_.empty()) keep.clear();
            built_score_key_ = score_key;
        }
        const std::string q = lib::lower(g_search);
        const bool search_versions = !q.empty() && (category_ == Category::PS1 || category_ == Category::PS2);
        const bool scored = has_scores(category_);
        const store::InstalledFilter installed =
            store::install_detectable(category_) ? cfg.installed_filter : store::InstalledFilter::Any;
        const bool only_installed = installed == store::InstalledFilter::Installed;
        int after_place = 0, after_search = 0, after_scores = 0, search_elsewhere = 0;
        for (int i = 0; i < (int)items.size(); ++i) {
            const Item& it = items[i];
            if (it.other_version && !search_versions) continue;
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
            if (installed != store::InstalledFilter::Any &&
                store::is_installed(it) != only_installed) continue;
            order_.push_back(i);
        }
        empty_reason_ = !order_.empty()                        ? Empty::None
                      : after_place == 0 && search_elsewhere == 0 ? (only_installed ? Empty::Installed : Empty::Regions)
                      : after_search == 0                        ? (search_elsewhere ? Empty::SearchElsewhere : Empty::Search)
                      : after_scores == 0                        ? Empty::Scores
                      : only_installed                            ? Empty::Installed
                                                                 : Empty::NotInstalled;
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
        if (homebrew_store_sort()) {
            const bool by_year = store::score_sort(cfg.sort) == store::ScoreSort::Year;
            std::stable_sort(order_.begin(), order_.end(), [&](int a, int b) {
                const store::ItemDetails& x = items[a].details();
                const store::ItemDetails& y = items[b].details();
                if (by_year) {
                    const std::string& dx = x.release_date;
                    const std::string& dy = y.release_date;
                    if (dx.empty() != dy.empty()) return dy.empty();
                    if (dx != dy) return cfg.ascending ? dx < dy : dx > dy;
                } else {
                    const uint64_t px = store::homebrew_popularity(x), py = store::homebrew_popularity(y);
                    if ((px == 0) != (py == 0)) return py == 0;
                    if (px != py) return cfg.ascending ? px < py : px > py;
                }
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
        if (score_by == store::ScoreSort::None && !homebrew_store_sort())
            std::stable_sort(order_.begin(), order_.end(), [&](int a, int b) {
                return ascending ? key_less(a, b) : key_less(b, a);
            });
        if (category_ == Category::Homebrew && cfg.homebrew_category != "All" && q.empty())
            std::stable_partition(order_.begin(), order_.end(), [&](int i) { return items[i].details().featured; });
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
        saved.key = key;
        saved.order = order_;
        saved.reason = (int)empty_reason_;
        place(keep);
    }

    std::string order_key() const {
        const auto cat = ctx.store.catalog();
        const auto& cfg = cat->config();
        std::string key = std::to_string(cat->generation()) + "|" + (cat->loaded() ? "1" : "0") + "|" +
                          std::to_string(cat->items(category_).size()) + "|" + g_search + "|" + cfg.sort + "|" +
                          (cfg.ascending ? "a" : "d") + "|" + cfg.homebrew_category + "|";
        for (const auto& r : cfg.regions) key += r + ",";
        const store::ScoreFilter& f = cfg.score_filter;
        key += "|" + std::to_string(f.min_score) + "," + std::to_string(f.genre) +
               (f.only_rated ? "r" : "");
        if (cfg.installed_filter != store::InstalledFilter::Any)
            key += "|i" + std::to_string((int)cfg.installed_filter) + "," + std::to_string(store::installed_generation());
        if (g_lucky) key += "|l" + std::to_string(g_lucky);
        return key;
    }

    bool boxed() const { return style().classic || style().cases; }
    int cols() const { return grid().cols; }
    int rows() const { return grid().rows; }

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
                const std::string& art = cover_of(items[order_[i]]);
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

    const std::string& cover_of(const Item& it) {
        auto found = covers_.find(&it);
        if (found != covers_.end()) return found->second;
        return covers_.emplace(&it, store::cover_source(it)).first->second;
    }

    void forget_stale_covers() {
        auto cat = ctx.store.catalog();
        if (cat == covers_catalog_ && covers_.size() <= kCoverSourcesKept) return;
        covers_.clear();
        covers_catalog_ = std::move(cat);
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

    void draw_featured_chip(Canvas& c, const Rect& r, const Item& it, int top) {
        if (it.category != Category::Homebrew || !it.details().featured) return;
        draw_chip(c, r.x + 12, top, T("Featured"), gfx::rgb(0x101010), gfx::rgb(0xF5C542), std::max(16, r.w / 14));
    }

    void draw_region_chip(Canvas& c, const Rect& r, const Item& it, int bottom) {
        const auto& cfg = ctx.store.catalog()->config();
        if (cfg.regions.size() < 2 && !(cfg.installed_filter == store::InstalledFilter::Installed && store::install_detectable(category_))) return;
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
        draw_game_box(c, r, cover_of(it), it.name, box_style(ctx, it), !focused, box_tag(it), art_box_w);
        if (needs_real_ps3(ctx, it)) draw_real_ps3_shade(c, r, std::max(4, r.w / 28));
        draw_badge(c, r.right() - 14, r.y + 14 + r.w * 135 / 1000, 14, s.status);
        if (s.status == Status::Downloading || s.status == Status::Queued)
            draw_progress(c, {r.x + 10, r.bottom() - 18, r.w - 20, 8}, s.progress);
        draw_score_chip(c, r, it, r.y + r.w * 135 / 1000 + 10);
        draw_featured_chip(c, r, it, r.y + r.w * 135 / 1000 + 10);
        draw_region_chip(c, r, it, r.bottom() - (s.status == Status::Downloading || s.status == Status::Queued ? 26 : 12));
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
        const BoxStyle platform = box_style(ctx, it);
        draw_cover(c, r, cover_of(it), it.name, art_w, on_art ? 220 : 0, false, &platform,
                   it.category == Category::Homebrew ? &it.details().homebrew_category : nullptr);
        if (needs_real_ps3(ctx, it)) draw_real_ps3_shade(c, r, st.cover_radius);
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
        draw_score_chip(c, r, it, r.y + 12);
        draw_featured_chip(c, r, it, r.y + 12);
        if (!on_art)
            draw_region_chip(c, r, it, r.bottom() - (s.status == Status::Downloading || s.status == Status::Queued ? 28 : 12));
        if (s.status == Status::Downloading || s.status == Status::Queued)
            draw_progress(c, {r.x + 12, r.bottom() - (on_art ? 16 : 20), r.w - 24, 6}, s.progress);
        if (on_art) {
            const int pad = 18;
            draw_ticker(c, Face::SansSemiBold, 26, r.x + pad, r.bottom() - 84, r.w - 2 * pad, it.name, t.text, true);
            draw_meta_line(c, Face::Sans, 22, r.x + pad, r.bottom() - 46, r.w - 2 * pad,
                           {{score_short(it), score_short_color(it)}, {size_text(it.size)}});
            return;
        }
        if (!st.captions) return;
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
        for (const std::string& label : filter_labels_) eyebrow += "  \xC2\xB7  " + label;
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

    int tab_;
    Category category_;
    std::vector<int> order_;
    std::shared_ptr<const std::vector<int>> order_shared_;
    int ahead_rows_ = 0;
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
    enum class Empty { None, Regions, Installed, NotInstalled, Search, SearchElsewhere, Scores };
    Empty empty_reason_ = Empty::None;
    uint64_t passing_until_ = 0;
    bool drew_passing_ = false;
    bool moving_ = false;
    std::unordered_map<const Item*, std::string> covers_;
    std::shared_ptr<store::Catalog> covers_catalog_;
    Backdrop backdrop_;
    uint64_t built_at_ = 0;
    bool covers_timed_ = false, covers_seen_ = false;
    int covers_waited_ = 0;
    std::string built_key_;
    std::vector<std::string> filter_labels_;
    std::string built_score_key_;
    uint32_t built_lucky_ = 0;
    uint64_t built_generation_ = 0;
    int selected_index_ = -1;
    std::string selected_url_;
};

}

namespace detail {
std::unique_ptr<Screen> make_store_screen(const Context& ctx, int tab, Category category) {
    return std::make_unique<StoreScreen>(ctx, tab, category);
}
}

}
