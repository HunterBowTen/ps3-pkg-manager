#include "ui/screens/common.h"
#include "core/i18n.h"
#include "ui/screens/backdrop.h"
#include "store/updater.h"
#include "ui/sound.h"

namespace ui {
using namespace detail;

namespace {

std::string critic_score_text(const Item& it) {
    const store::Score& s = it.score;
    if (!has_scores(it.category) || !s.critic) return "";
    std::string text = std::to_string(s.critic);
    if (s.critic_n) text += " (" + Tn(s.critic_n, "{1} critic", "{1} critics", {lib::format_count(s.critic_n)}) + ")";
    text += std::string(" - ") + ((s.flags & store::Score::kOtherPlatform) ? T("Metacritic, another platform") : "Metacritic");
    if (s.flags & store::Score::kMustPlay) text += std::string(", ") + T("must-play");
    return text;
}

std::string user_score_text(const Item& it) {
    const store::Score& s = it.score;
    if (!has_scores(it.category) || !s.user) return "";
    std::string text = std::to_string(s.user);
    if (s.user_n) text += " (" + Tn(s.user_n, "{1} rating", "{1} ratings", {lib::format_count(s.user_n)}) + ")";
    if (s.stars) {
        char stars[16];
        snprintf(stars, sizeof stars, "%.1f", s.stars / 100.0);
        text += " - " + Tf("PS Store {1} stars", {stars});
    }
    return text;
}

std::vector<std::string> critic_notes(const Item& it) {
    const store::Score& s = it.score;
    std::vector<std::string> notes;
    if (s.critic_n) notes.push_back(Tn(s.critic_n, "{1} critic", "{1} critics", {lib::format_count(s.critic_n)}));
    if (s.flags & store::Score::kOtherPlatform) notes.push_back(T("another platform"));
    if (s.flags & store::Score::kMustPlay) notes.push_back(T("must-play"));
    return notes;
}

std::vector<std::string> user_notes(const Item& it) {
    const store::Score& s = it.score;
    std::vector<std::string> notes;
    if (s.user_n) notes.push_back(Tn(s.user_n, "{1} rating", "{1} ratings", {lib::format_count(s.user_n)}));
    return notes;
}

std::string bracketed(const std::vector<std::string>& notes) {
    std::string text;
    for (const std::string& note : notes) text += (text.empty() ? " (" : ", ") + note;
    return text.empty() ? text : text + ")";
}

struct Picture { std::string ref, label; };
std::vector<Picture> pictures_of(const Item& item) {
    std::vector<Picture> out;
    const store::ItemDetails& d = item.details();
    const int shots = (int)d.screenshots.size();
    for (int i = 0; i < shots; ++i)
        out.push_back({d.screenshots[i], Tf("Screenshot {1} of {2}", {std::to_string(i + 1), std::to_string(shots)})});
    for (const auto& art : d.artwork)
        out.push_back({art, T(lib::starts_with(art, "pkg:") ? N_("XMB background, from the package") : N_("Artwork"))});
    return out;
}

class GalleryScreen : public Screen {
public:
    GalleryScreen(const Context& context, const Item& item, int index)
        : Screen(context), name_(item.name), pictures_(pictures_of(item)), index_(index) {}
    ~GalleryScreen() override { store::forget_full_pictures(); }
    bool fullscreen() const override { return true; }
    bool own_background() const override { return true; }
    bool animating() const override { return loading_; }
    std::vector<Hint> hints() const override {
        std::vector<Hint> out{{kCircle, N_("Back")}};
        if (pictures_.size() > 1) out.push_back({kLeft | kRight, N_("Browse")});
        return out;
    }

    void update(const Input& in) override {
        if (in.press(kCircle)) { ctx.app.pop(); return; }
        const int n = (int)pictures_.size();
        if (n == 0) return;
        const int was = index_;
        if (in.repeat(kLeft) || in.repeat(kL1)) index_ = (index_ + n - 1) % n;
        if (in.repeat(kRight) || in.repeat(kR1)) index_ = (index_ + 1) % n;
        if (index_ != was) sound(Sfx::Move);
        if (index_ != was) store::forget_full_pictures();
    }

    void draw(Canvas& c) override {
        const Theme& t = theme();
        const Metrics& m = ctx.metrics;
        c.fill({0, 0, c.width(), c.height()}, gfx::rgb(0x000000));
        const int n = (int)pictures_.size();
        const std::string source = n == 0 ? "" : store::screenshot_source(pictures_[index_].ref);
        int nw = 0, nh = 0;
        gfx::image_natural_size(source, nw, nh);
        const gfx::Image* image = source.empty() ? nullptr :
            gfx::image_get(source, nw > 0 ? nw : store::kShotWidth, nh > 0 ? nh : store::kShotHeight);
        loading_ = !source.empty() && !image && gfx::image_state(source) == gfx::ImageState::Loading;
        if (image) c.draw_image(*image, (c.width() - image->lw()) / 2, (c.height() - image->lh()) / 2);
        else if (loading_) draw_spinner(c, c.width() / 2, c.height() / 2, 40);
        else {
            const std::string text = T(n == 0 ? N_("No pictures for this title.") : N_("This picture could not be loaded."));
            gfx::draw_text(c, Face::Sans, m.body_px, (c.width() - gfx::text_width(Face::Sans, m.body_px, text)) / 2, c.height() / 2, text, t.muted);
        }
        c.fill_vgradient({0, 0, c.width(), 170}, gfx::with_alpha(gfx::rgb(0x000000), 190), gfx::with_alpha(gfx::rgb(0x000000), 0));
        const int name_y = m.header_cy - 13, span = m.right - m.edge_x;
        draw_ticker(c, Face::SansBold, 36, m.edge_x, name_y, span - std::min(560, span / 2), name_, gfx::rgb(0xFFFFFF),
                    true);
        if (n > 0) {
            const std::string& where = pictures_[index_].label;
            gfx::draw_text(c, Face::Sans, m.body_px, m.right - gfx::text_width(Face::Sans, m.body_px, where), name_y + 4,
                           where, gfx::rgb(0xFFFFFF));
        }
        draw_footer(c, m, hints(), &ctx.app);
    }

private:
    std::string name_;
    std::vector<Picture> pictures_;
    int index_ = 0;
    bool loading_ = false;
};

class DetailsScreen : public Screen {
public:
    DetailsScreen(const Context& context, Item item) : Screen(context), item_(std::move(item)) {
        const Item shown = item_;
        lib::async<lib::Json>(metadata_token_, [shown] { return store::load_game_metadata(shown); },
            [this](lib::Json& info) {
                store::apply_game_metadata(item_, info);
                info_loaded_ = true;
            });
    }

    ~DetailsScreen() override {
        *metadata_token_ = true;
        if (!automatic_key_.empty()) metadata_attempts().erase(automatic_key_);
    }
    bool animating() const override { return metadata_busy_; }

    bool own_background() const override { return true; }
    std::vector<Hint> hints() const override {
        std::vector<Hint> h = {{kCircle, N_("Back")}, {kUp | kDown, N_("Scroll")}};
        if (has_options()) h.push_back({kStart, N_("Options")});
        h.push_back({kCross, N_("Select")});
        return h;
    }
    FooterNote footer_note() const override { return free_space_note(ctx, &item_); }
    std::string subject() const override { return item_.name; }

    bool point_at(int id) override {
        if (id >= kThumbTarget && id < kThumbTarget + strip_count_) {
            zone_ = kStrip;
            strip_focus_ = id - kThumbTarget;
            return true;
        }
        if (id == kTextTarget && long_text_) {
            zone_ = kText;
            return true;
        }
        if (id < 0 || id >= (int)actions().size()) return false;
        zone_ = kButtons;
        focus_ = id;
        return true;
    }

    void update(const Input& in) override {
        if (in.press(kCircle)) {
            ctx.app.pop();
            return;
        }
        if (!metadata_started_ && info_loaded_) { metadata_started_ = true; auto_metadata(); }
        if (in.press(kStart)) { open_title_options(); return; }
        const auto actions = this->actions();
        if (!has_zone(zone_)) zone_ = kButtons;
        const int was_zone = zone_, was = focus_, was_thumb = strip_focus_;
        if (in.repeat(kDown)) {
            const int next = zone_after(zone_, 1);
            if (zone_ != kButtons && span(zone_).bottom + 24 - scroll_ > view_h_) {
                scroll_ = std::min(max_scroll_, scroll_ + 64);
            } else if (next != zone_) {
                zone_ = next;
                scroll_ = std::max(scroll_, std::min(max_scroll_, std::max(0, span(next).bottom + 24 - view_h_)));
            } else {
                scroll_ = std::min(max_scroll_, scroll_ + 64);
            }
        }
        if (in.repeat(kUp)) {
            const int rest = std::max(0, span(zone_).top - 16);
            if (zone_ == kButtons || scroll_ > rest) {
                scroll_ = std::max(zone_ == kButtons ? 0 : rest, scroll_ - 64);
            } else {
                zone_ = zone_after(zone_, -1);
                scroll_ = zone_ == kButtons ? 0 : std::min(scroll_, std::max(0, span(zone_).top - 16));
            }
        }
        if (zone_ == kButtons) {
            if (in.repeat(kLeft)) focus_ = std::max(0, focus_ - 1);
            if (in.repeat(kRight)) focus_ = std::min((int)actions.size() - 1, focus_ + 1);
        } else if (zone_ == kStrip) {
            if (in.repeat(kLeft)) strip_focus_ = std::max(0, strip_focus_ - 1);
            if (in.repeat(kRight)) strip_focus_ = std::min(strip_count_ - 1, strip_focus_ + 1);
        }
        focus_ = std::min(focus_, (int)actions.size() - 1);
        if (focus_ != was || zone_ != was_zone || strip_focus_ != was_thumb) sound(Sfx::Move);
        if (!in.press(kCross)) return;
        if (zone_ == kText) expanded_ = !expanded_;
        else if (zone_ == kStrip) ctx.app.push(std::make_unique<GalleryScreen>(ctx, item_, strip_focus_));
        else if (focus_ >= 0) actions[focus_].run();
    }

    void draw(Canvas& c) override {
        const Theme& t = theme();
        const Style& st = style();
        const bool classic = st.classic;
        const std::string art = store::cover_source(item_);
        backdrop_.draw(ctx, c, art, classic ? 0 : 1);
        const auto jobs = ctx.store.downloads().snapshot();
        const StatusInfo s = page_status(jobs);

        const Metrics& m = ctx.metrics;
        int x, y = m.details_top;
        Rect cover;
        if (classic) {
            const int bw = m.details_box_w, bh = box_height(bw);
            const Rect box{m.margin_x + 30, m.details_top, bw, bh};
            draw_game_box(c, box, art, item_.name, box_style(ctx, item_), true, box_tag(item_));
            draw_badge(c, box.right() - 26, box.y + 26 + bw * 135 / 1000, 24, s.status);
            cover = box;
            x = box.right() + m.details_gap + 16;
        } else {
            const int aspect = cover_aspect(item_.category), side = m.details_cover;
            const Rect box{m.margin_x, m.details_top, side * 1000 / std::max(1000, aspect), side * std::min(1000, aspect) / 1000};
            draw_cover(c, box, art, item_.name, 0, 0, true, nullptr,
                       item_.category == Category::Homebrew ? &item_.details().homebrew_category : nullptr);
            draw_badge(c, box.right() - 30, box.y + 30, 20, s.status);
            cover = box;
            x = box.right() + m.details_gap;
        }
        const int w = m.right - x;
        if (classic) {
            y += gfx::draw_wrapped(c, Face::SansBold, 54, x, y, w, item_.name, t.text, 2) + 18;
            int cx = x;
            const Color chip_bg = gfx::with_alpha(t.text, 30);
            cx += draw_chip(c, cx, y, T(store::category_name(item_.category)), t.accent_text, t.accent, 24) + 12;
            cx += draw_chip(c, cx, y, item_.region, t.text, chip_bg, 24) + 12;
            const std::string v = version_text(item_);
            if (!v.empty()) cx += draw_chip(c, cx, y, v, t.text, chip_bg, 24) + 12;
            const std::string box = box_label(box_style(ctx, item_));
            if (box != store::category_name(item_.category)) cx += draw_chip(c, cx, y, box, t.text, chip_bg, 24) + 12;
            if (s.status != Status::None)
                draw_chip(c, cx, y, status_label(s.status), gfx::rgb(0x0A0F1C), status_color(s.status), 24);
            y += 76;
        } else {
            draw_meta_line(c, Face::Sans, 24, x, y, w,
                           {{T(store::category_name(item_.category))}, {item_.region}, {version_text(item_)},
                            {item_.size ? size_text(item_.size) : ""}});
            y += 40;
            y += gfx::draw_wrapped(c, Face::SansBold, 56, x, y, w, item_.name, t.text, 2) + 10;
            const store::Score& sc = item_.score;
            std::string lead = score_short(item_), users;
            if (has_scores(item_.category) && sc.critic) {
                lead += bracketed(critic_notes(item_));
                if (sc.user) users = Tf("Users {1}", {std::to_string(sc.user)}) + bracketed(user_notes(item_));
            } else if (has_scores(item_.category) && sc.user) {
                lead += bracketed(user_notes(item_));
            }
            const int mw = draw_meta_line(c, Face::SansSemiBold, 24, x, y, w,
                           {{lead, score_short_color(item_)}, {users},
                            {s.status != Status::None ? status_label(s.status) : "", status_color(s.status)}});
            y += mw > 0 ? 58 : 18;
        }

        const auto actions = this->actions();
        int bx = x;
        for (int i = 0; i < (int)actions.size(); ++i) {
            const bool on = zone_ == kButtons && i == focus_;
            const bool gear = actions[i].label == "Options";
            const std::string label = T(actions[i].label);
            const int px = 27, bwid = gfx::text_width(Face::SansSemiBold, px, label) + 64 + (gear ? 36 : 0);
            if (bx > x && bx + bwid > x + w) {
                bx = x;
                y += 84;
            }
            const Rect r{bx, y, bwid, 68};
            ctx.app.add_target(r, i);
            Color ink = on ? t.accent_text : t.text;
            if (classic && on) {
                c.fill_rounded(r, 14, t.accent);
                c.stroke_rounded({r.x - 4, r.y - 4, r.w + 8, r.h + 8}, 17, 3, t.focus);
            } else if (classic) {
                c.fill_rounded(r, 14, gfx::with_alpha(t.surface_hi, 230));
            } else if (on) {
                c.fill_rounded(r, 12, i == 0 ? st.cta : t.accent);
                ink = i == 0 ? st.cta_text : t.accent_text;
            } else {
                c.fill_rounded(r, 12, gfx::with_alpha(t.text, 26));
            }
            if (gear) {
                const Color color = ink;
                const int gx = r.x + 36, gy = r.y + r.h / 2;
                c.stroke_circle(gx, gy, 10, 4, color);
                for (int tooth = 0; tooth < 8; ++tooth) {
                    const double angle = tooth * 3.141592653589793 / 4;
                    c.line(gx + cos(angle) * 10, gy + sin(angle) * 10, gx + cos(angle) * 15, gy + sin(angle) * 15, 4, color);
                }
            }
            gfx::draw_text(c, Face::SansSemiBold, px, r.x + 32 + (gear ? 36 : 0), r.y + (r.h - gfx::font_metrics(Face::SansSemiBold, px).line_height) / 2,
                           label, ink);
            bx += bwid + 16;
        }
        y += 100;
        if (metadata_busy_) {
            gfx::draw_text(c, Face::Sans, m.small_px, x, y, T("Looking up game information..."), t.muted);
            y += 42;
        }
        if (needs_real_ps3(ctx, item_)) {
            y += gfx::draw_wrapped(c, Face::Sans, m.small_px, x, y, w,
                                   T("Needs a real PS3: it changes the console's system software or uses its hardware, "
                                     "which RPCS3 does not emulate. You can still download it."),
                                   t.warning, 3) + 14;
        }
        const std::string install_path = item_install_path(item_, jobs);
        const auto install = store::installation_progress(install_path);
        const bool install_held = store::installation_uses_file(install_path);
        if (install_held && install.attention != store::InstallAttention::None) {
            y += gfx::draw_wrapped(c, Face::Sans, m.small_px, x, y, w, T(install.message) + " " + T("Select Resolve installation."),
                                   t.warning, 5) + 14;
        } else if (s.status != Status::Installed) for (const auto& job : jobs) {
            if (job.item.url != item_.url) continue;
            std::string note;
            Color color = t.warning;
            if (job.state == store::JobState::Done && job.install_state == store::DownloadInstallState::Failed)
                note = T("Downloaded successfully. Installation failed. The PKG is kept; select Install to retry.");
            else if (job.state == store::JobState::Done && job.install_state == store::DownloadInstallState::Unverified)
                note = T("Downloaded successfully. The installation could not be verified, so it is not marked as installed. "
                         "The PKG is kept; select Install to retry.");
            else if (job.state == store::JobState::Failed) {
                note = Tf("Download failed: {1}", {store::job_message(job)});
                color = t.error;
            } else if (job.state == store::JobState::Paused && !job.message.empty() && job.message != "Paused.")
                note = store::job_message(job);
            if (note.empty()) continue;
            y += gfx::draw_wrapped(c, Face::Sans, m.small_px, x, y, w, note, color, 3) + 14;
            break;
        }

        if (install_held && install.attention != store::InstallAttention::None) {
        } else if (install_held && install.state != store::InstallTaskState::Failed) {
            draw_progress(c, {x, y, std::min(w, 900), 14}, std::max(0, install.percent) / 100.f);
            gfx::draw_text(c, Face::Sans, m.small_px, x, y + 26, install_progress_text(install), t.muted);
            y += 80;
        }

        for (const auto& j : jobs) {
            if (j.item.url != item_.url || j.state != store::JobState::Downloading) continue;
            draw_progress(c, {x, y, std::min(w, 900), 14}, j.total ? (float)((double)j.done / j.total) : 0.f);
            std::string line = Tf("{1} of {2}", {lib::format_bytes(j.done), lib::format_bytes(j.total)});
            if (j.speed > 0) line += "  \xC2\xB7  " + lib::format_bytes((uint64_t)j.speed) + "/s  \xC2\xB7  " +
                                     time_left_text((double)(j.total - j.done) / j.speed);
            gfx::draw_text(c, Face::Sans, m.small_px, x, y + 26, line, t.muted);
            y += 80;
        }

        const Sheet info = sheet(classic);
        std::vector<Row> about = info.about;
        const int side_px = m.small_px, side_row = gfx::font_metrics(Face::Sans, side_px).line_height + 14;
        const int side_top = cover.bottom() + 34;
        if (cover.w >= 340 && side_top + (int)info.side.size() * side_row <= m.footer_top - 16) {
            int sy = side_top;
            for (const Row& r : info.side) {
                const std::string label = T(r.label);
                const int label_w = gfx::draw_text(c, Face::Sans, side_px, cover.x, sy, label, t.faint);
                const std::string value = gfx::ellipsize(Face::SansSemiBold, side_px, r.value, cover.w - label_w - 24);
                gfx::draw_text(c, Face::SansSemiBold, side_px, cover.right() - gfx::text_width(Face::SansSemiBold, side_px, value),
                               sy, value, r.color ? r.color : t.text);
                sy += side_row;
            }
        } else {
            about.insert(about.begin(), info.side.begin(), info.side.end());
        }

        const int facts_top = y;
        const Rect view{x, facts_top, w, m.footer_top - facts_top - 16};
        view_h_ = view.h;
        auto in_view = [&](const Rect& r) { return r.bottom() > view.y && r.y < view.bottom(); };
        c.push_clip({x - 12, view.y, w + 24, view.h});
        y -= scroll_;
        const store::ItemDetails& d = item_.details();
        long_text_ = false;
        if (d.description.empty()) {
            y += gfx::draw_wrapped(c, Face::Sans, m.body_px, x, y, w, T("No overview supplied for this title."), t.muted, 2) + 24;
        } else {
            long_text_ = description_lines(d.description, w) > kCollapsedLines;
            const int text_top = y;
            int lines_left = expanded_ ? 1000 : kCollapsedLines;
            const int line_h = std::max(1, gfx::font_metrics(Face::Sans, m.body_px).line_height);
            for (const std::string& paragraph : lib::split(d.description, '\n')) {
                if (lines_left <= 0) break;
                if (lib::trim(paragraph).empty()) { y += line_h / 2; continue; }
                const int used = gfx::draw_wrapped(c, Face::Sans, m.body_px, x, y, w, paragraph, t.muted, lines_left);
                lines_left -= used / line_h;
                y += used;
            }
            if (long_text_) {
                const bool on = zone_ == kText;
                const std::string more = T(expanded_ ? N_("Less") : N_("More"));
                const int px = m.small_px, lh = gfx::font_metrics(Face::SansSemiBold, px).line_height;
                const Rect pill{x, y + 10, gfx::text_width(Face::SansSemiBold, px, more) + 44, lh + 16};
                c.fill_rounded(pill, pill.h / 2, on ? t.accent : gfx::with_alpha(t.text, 26));
                gfx::draw_text(c, Face::SansSemiBold, px, pill.x + 22, pill.y + 8, more, on ? t.accent_text : t.text);
                if (in_view(pill)) ctx.app.add_target(pill, kTextTarget);
                y = pill.bottom();
            }
            text_span_ = {text_top + scroll_ - facts_top, y + scroll_ - facts_top};
            y += 28;
        }

        const auto pictures = pictures_of(item_);
        strip_count_ = 0;
        if (!pictures.empty()) {
            const int gap = 16, across = w >= 1000 ? 4 : 3;
            const int tw = (w - (across - 1) * gap) / across, th = tw * store::kThumbHeight / store::kThumbWidth;
            strip_count_ = std::min((int)pictures.size(), across);
            strip_focus_ = std::max(0, std::min(strip_focus_, strip_count_ - 1));
            for (int i = 0; i < strip_count_; ++i) {
                const Rect r{x + i * (tw + gap), y, tw, th};
                c.fill_rounded(r, 12, gfx::with_alpha(t.surface_hi, 200));
                if (!in_view(r)) continue;
                const gfx::Image* image = gfx::image_get(
                    store::thumbnail_source(pictures[i].ref, store::kThumbWidth, store::kThumbHeight), tw, th, gfx::Fit::Cover);
                if (image) c.draw_image_rounded(*image, r.x, r.y, 12);
                if (i == strip_count_ - 1 && (int)pictures.size() > strip_count_) {
                    c.fill_rounded(r, 12, gfx::with_alpha(gfx::rgb(0x000000), 150));
                    const std::string rest = "+" + std::to_string(pictures.size() - strip_count_);
                    gfx::draw_text(c, Face::SansSemiBold, m.head_px, r.x + (r.w - gfx::text_width(Face::SansSemiBold, m.head_px, rest)) / 2,
                                   r.y + (r.h - gfx::font_metrics(Face::SansSemiBold, m.head_px).line_height) / 2, rest,
                                   gfx::rgb(0xFFFFFF));
                }
                if (zone_ == kStrip && i == strip_focus_) c.stroke_rounded({r.x - 4, r.y - 4, r.w + 8, r.h + 8}, 15, 3, t.focus);
                ctx.app.add_target(r, kThumbTarget + i);
            }
            strip_span_ = {y + scroll_ - facts_top, y + th + scroll_ - facts_top};
            y += th + 32;
        }

        auto group = [&](const char* title, const std::vector<Row>& rows, int gx, int gw, int top) {
            if (rows.empty()) return 0;
            int gy = top;
            gfx::draw_text(c, Face::SansSemiBold, m.body_px, gx, gy, T(title), t.text);
            gy += gfx::font_metrics(Face::SansSemiBold, m.body_px).line_height + 8;
            c.fill({gx, gy, gw, 2}, gfx::with_alpha(t.text, 36));
            gy += 14;
            int label_w = 170;
            for (const Row& r : rows) label_w = std::max(label_w, gfx::text_width(Face::Sans, m.body_px, T(r.label)) + 28);
            label_w = std::min(label_w, gw / 2);
            for (const Row& r : rows) {
                gfx::draw_text(c, Face::Sans, m.body_px, gx, gy, gfx::ellipsize(Face::Sans, m.body_px, T(r.label), label_w - 12),
                               t.faint);
                draw_ticker(c, Face::Sans, m.body_px, gx + label_w, gy, gw - label_w, r.value, r.color ? r.color : t.text, true);
                gy += 46;
            }
            return gy - top;
        };
        constexpr int between = 56;
        if (!about.empty() && !info.package.empty() && w >= 900) {
            const int gw = (w - between) / 2;
            y += std::max(group(N_("About"), about, x, gw, y), group(N_("Package"), info.package, x + gw + between, gw, y));
        } else {
            y += group(N_("About"), about, x, w, y);
            if (!about.empty() && !info.package.empty()) y += 24;
            y += group(N_("Package"), info.package, x, w, y);
        }
        c.pop_clip();
        max_scroll_ = std::max(0, y + scroll_ - m.footer_top + 32);
        scroll_ = std::min(scroll_, max_scroll_);
        if (max_scroll_ > 0)
            draw_scrollbar(c, {m.right + 14, view.y, 6, view.h}, scroll_, view.h, view.h + max_scroll_);
    }

private:
    static constexpr int kButtons = 0, kText = 1, kStrip = 2;
    static constexpr int kTextTarget = 1000, kThumbTarget = 2000;
    static constexpr int kCollapsedLines = 5;
    struct Span {
        int top = 0, bottom = 0;
    };
    struct Row {
        const char* label;
        std::string value;
        Color color = 0;
    };
    struct Sheet {
        std::vector<Row> side, about, package;
    };

    Sheet sheet(bool classic) const {
        const Theme& t = theme();
        const store::ItemDetails& d = item_.details();
        const std::string firmware = item_.min_fw.empty() || item_.min_fw == "?.??" ? "" : item_.min_fw;
        const std::string size = classic && item_.size ? size_text(item_.size) : "";
        Sheet s;
        if (item_.category == Category::Homebrew) {
            s.side = {{N_("Category"), T(d.homebrew_category)},
                      {N_("Version"), item_.version.empty() ? T("Unknown") : item_.version},
                      {N_("Installed version"), store::is_installed(item_) ? store::installed_package_version(item_) : ""},
                      {N_("Latest release"), d.latest_release_date.empty() ? T("Unknown") : d.latest_release_date},
                      {N_("Required firmware"), firmware.empty() ? T("Unknown") : firmware},
                      {N_("Size"), size}};
            s.about = {{"Credits", d.developer.empty() ? T("Not supplied") : d.developer},
                       {N_("Project"), d.metadata_source.empty() ? host_of(item_.url) : d.metadata_source}};
            s.package = {{N_("Title ID"), item_.title_id}, {N_("File"), store::package_path(item_)}};
        } else {
            const std::string& src = d.metadata_source;
            const std::string information = lib::starts_with(src, "https://store.playstation.com/") ? "PlayStation Store" :
                lib::starts_with(src, "https://github.com/libretro-thumbnails/") ? T("Screenshots: libretro-thumbnails") : "";
            const bool scored = has_scores(item_.category);
            s.side = {{N_("Release date"), d.release_date.empty() && scored && item_.score.year ? std::to_string(item_.score.year)
                                                                                                 : d.release_date},
                      {N_("Genre"), d.genres},
                      {N_("Players"), d.players},
                      {N_("Age rating"), d.rating},
                      {N_("Required firmware"), firmware},
                      {N_("Version"), item_.version},
                      {N_("Size"), size}};
            s.about = {{N_("Publisher"), d.publisher},
                       {N_("Developer"), d.developer},
                       {N_("Languages"), d.languages},
                       {N_("Critic score"), classic ? critic_score_text(item_) : ""},
                       {N_("User score"), classic ? user_score_text(item_) : ""},
                       {N_("Popularity"), scored && item_.score.pop ? std::to_string(item_.score.pop) + " / 100" : ""},
                       {N_("Information"), information}};
            s.package = {{N_("Title ID"), item_.title_id}};
            content::Backend& backend = ctx.content;
            const std::string rap = lib::trim(item_.rap);
            if (backend.caps().licenses && item_.category != Category::Emulators && !rap.empty()) {
                const std::string label = backend.license_label(rap);
                const bool fine = label == "Supplied by list" || label == "Not required by list";
                s.package.push_back({N_("Licence"), T(label), fine ? 0 : t.warning});
            }
            s.package.push_back({N_("Source"), host_of(item_.url)});
            s.package.push_back({N_("File"), store::package_path(item_)});
            if (item_.category == Category::Avatars || item_.category == Category::Themes) {
                const std::string art = backend.package_art_problem();
                if (!art.empty()) s.package.push_back({N_("Pictures"), T(art), t.warning});
            }
        }
        for (std::vector<Row>* rows : {&s.side, &s.about, &s.package})
            rows->erase(std::remove_if(rows->begin(), rows->end(), [](const Row& r) { return r.value.empty(); }), rows->end());
        return s;
    }

    int description_lines(const std::string& text, int w) {
        if (lines_of_ != text.size() || lines_w_ != w) {
            lines_of_ = text.size();
            lines_w_ = w;
            lines_ = 0;
            for (const std::string& paragraph : lib::split(text, '\n'))
                if (!lib::trim(paragraph).empty())
                    lines_ += (int)gfx::wrap_text(Face::Sans, ctx.metrics.body_px, paragraph, w).size();
        }
        return lines_;
    }

    bool has_zone(int zone) const { return zone == kButtons || (zone == kText && long_text_) || (zone == kStrip && strip_count_ > 0); }
    int zone_after(int zone, int step) const {
        for (int z = zone + step; z >= kButtons && z <= kStrip; z += step)
            if (has_zone(z)) return z;
        return zone;
    }
    Span span(int zone) const { return zone == kText ? text_span_ : zone == kStrip ? strip_span_ : Span(); }

    int zone_ = kButtons, strip_focus_ = 0, strip_count_ = 0, view_h_ = 0;
    bool expanded_ = false, long_text_ = false;
    Span text_span_, strip_span_;
    size_t lines_of_ = 0;
    int lines_w_ = 0, lines_ = 0;
    int scroll_ = 0, max_scroll_ = 0;
    lib::CancelToken metadata_token_ = lib::make_token();
    mutable uint64_t options_checked_ = 0;
    mutable bool has_options_ = false;
    bool metadata_busy_ = false;
    bool metadata_started_ = false;
    bool info_loaded_ = false;
    std::string automatic_key_;
    bool background_busy_ = false;
    bool patch_check_busy_ = false;
    size_t version_scan_ = (size_t)-1;
    int version_shown_ = -1;

    static std::set<std::string>& metadata_attempts() {
        static std::set<std::string> attempted;
        return attempted;
    }

    static std::set<std::string>& deleting() {
        static std::set<std::string> titles;
        return titles;
    }

    static void delete_title(const Context& ctx, const Item& item) {
        if (!deleting().insert(item.title_id).second) return;
        ctx.app.toast(Tf("Deleting {1}...", {item.name}));
        lib::async<store::InstallResult>(nullptr, [item, &ctx = ctx] { return ctx.content.remove(item); },
            [item, &ctx = ctx](store::InstallResult& result) {
                deleting().erase(item.title_id);
                store::refresh_installed(true);
                forget_file_states();
                ctx.app.toast(result.message);
            });
    }

    StatusInfo page_status(const std::vector<store::Job>& jobs) const {
        StatusInfo s = full_status(ctx, item_, jobs);
        if (s.status != Status::Installed || store::is_installed_version(item_)) return s;
        const auto file = file_state(ctx, item_);
        s.status = file == store::Downloads::FileState::Complete ? Status::Downloaded
                   : file == store::Downloads::FileState::Partial ? Status::Partial : Status::None;
        return s;
    }

    std::vector<int> version_indexes() {
        const store::ItemDetails& d = item_.details();
        if (!item_.other_version) {
            std::vector<int> indexes;
            if (d.versions.empty()) return indexes;
            indexes.push_back(-1);
            indexes.insert(indexes.end(), d.versions.begin(), d.versions.end());
            return indexes;
        }
        const auto cat = ctx.store.catalog();
        const auto& items = cat->items(item_.category);
        const int count = (int)items.size();
        if (version_scan_ != items.size()) {
            version_scan_ = items.size();
            version_shown_ = -1;
            for (int i = 0; i < count && version_shown_ < 0; ++i) {
                if (!items[i].has_details()) continue;
                for (int member : items[i].details().versions)
                    if (member >= 0 && member < count && items[member].url == item_.url) {
                        version_shown_ = i;
                        break;
                    }
            }
        }
        if (version_shown_ < 0 || version_shown_ >= count) return {};
        std::vector<int> indexes{version_shown_};
        const auto& members = items[version_shown_].details().versions;
        indexes.insert(indexes.end(), members.begin(), members.end());
        return indexes;
    }

    static void message(const Context& ctx, const std::string& title, const std::string& text) {
        open_menu(ctx, title, {{N_("OK"), nullptr, [] {}, nullptr}}, text);
    }

    bool has_options() const {
        const uint64_t now = ctx.clock().now_ms();
        if (!options_checked_ || now - options_checked_ >= 1000) {
            options_checked_ = now ? now : 1;
            has_options_ = !const_cast<DetailsScreen*>(this)->title_options().empty();
        }
        return has_options_;
    }

    void open_title_options() {
        std::vector<MenuItem> options = title_options();
        if (options.empty()) return;
        open_menu(ctx, N_("Options"), std::move(options), item_.name);
    }

    std::vector<MenuItem> title_options() {
        const Item item = item_;
        std::vector<MenuItem> options;
        if (item.category != Category::Homebrew && store::needs_game_metadata(item))
            options.push_back({N_("Find game info"), nullptr, [this] { find_metadata(); }, nullptr});
        if (title_updates_checkable(item))
            options.push_back({patch_check_busy_ ? N_("Checking…") : N_("Check for update"), nullptr,
                               [this] { check_title_update(); }, nullptr});
        content::Backend& backend = ctx.content;
        if (page_status(ctx.store.downloads().snapshot()).status == Status::Installed) {
            if (file_state(ctx, item) == store::Downloads::FileState::Complete)
                options.push_back({install_label(ctx, true), nullptr,
                                   [item, &ctx = ctx] { run_install(ctx, store::package_path(item), item); }, nullptr});
            else
                options.push_back({N_("Download again"), nullptr, [item, &ctx = ctx] { get_item_direct(ctx, item); }, nullptr});
        }
        if (backend.caps().pending_tasks && backend.waiting_install(item)) {
            MenuItem waiting{N_("Delete PKG waiting in the XMB"), nullptr, [item, &ctx = ctx] {
                confirm(ctx, N_("Delete the waiting PKG?"), item.name + "\n" +
                    Tf("The PKG waiting in the XMB ({1}) is deleted. Anything already installed is kept.",
                       {T(ctx.content.strings().pending_place)}), N_("Delete PKG"), [item, &ctx = ctx] {
                        std::string message;
                        ctx.content.remove_waiting(item, message);
                        forget_file_states(); ctx.app.toast(message);
                    });
            }, nullptr};
            waiting.destructive = true; options.push_back(waiting);
        }
        if (backend.caps().pending_tasks && backend.in_downloads(item)) {
            MenuItem queued{N_("Remove from the XMB's downloads"), nullptr, [item, &ctx = ctx] {
                confirm(ctx, N_("Stop the background download?"), item.name + "\n" +
                    T("The XMB stops downloading it and its partial package is deleted."), N_("Remove"), [item, &ctx = ctx] {
                        std::string message;
                        ctx.content.remove_from_downloads(item, message);
                        forget_file_states(); ctx.app.toast(message);
                    });
            }, nullptr};
            queued.destructive = true; options.push_back(queued);
        }
        std::set<std::string> paths;
        const auto has_download = [](const std::string& path) {
            return lib::file_exists(path) || lib::file_exists(path + ".part");
        };
        std::vector<std::string> roots{store::console_download_path()};
        for (const auto& drive : store::connected_usb_drives()) roots.push_back(drive);
        for (const auto& root : roots) {
            const std::string path = lib::join_path(root, store::package_file_name(item, root));
            if (has_download(path)) paths.insert(path);
        }
        for (const auto& job : ctx.store.downloads().snapshot())
            if (job.item.title_id == item.title_id && has_download(job.path)) paths.insert(job.path);
        for (const auto& path : paths) {
            const std::string label = std::string(T(lib::file_exists(path) ? N_("Delete downloaded PKG") : N_("Delete partial download"))) +
                (paths.size() > 1 ? " (" + download_location_name(path) + ")" : "");
            MenuItem remove{label, [path] {
                return lib::format_bytes(lib::file_exists(path) ? lib::file_size(path) : lib::http_partial_bytes(path));
            }, [item, path, &ctx = ctx] {
                confirm(ctx, N_("Delete download files?"), item.name + "\n" + path + "\n" +
                    T("Partial files and resume data are also deleted. The installed game or app is kept."), N_("Delete download"), [path, &ctx = ctx] {
                        std::string problem;
                        const bool deleted = store::delete_downloaded_package(path, problem);
                        forget_file_states(); ctx.app.toast(deleted ? N_("Download files deleted.") : problem);
                    });
            }, nullptr};
            remove.destructive = true; options.push_back(remove);
        }
        return options;
    }

    bool title_updates_checkable(const Item& item) const {
        if (item.category != Category::Games && item.category != Category::Demos && item.category != Category::Apps)
            return false;
        return ctx.content.box(item) == content::Box::PS3 && store::app_delete_problem(item).empty() &&
               store::is_installed(item);
    }

    void check_title_update() {
        if (patch_check_busy_) return;
        patch_check_busy_ = true;
        const Item item = item_;
        ctx.app.toast(N_("Checking…"));
        lib::async<store::updater::TitlePatchCheck>(
            metadata_token_, [item] { return store::updater::check_title_patches(item.title_id); },
            [this, item, &ctx = ctx](store::updater::TitlePatchCheck& check) {
                patch_check_busy_ = false;
                if (!check.ok) {
                    ctx.app.toast(T(check.problem));
                    return;
                }
                const std::string installed = store::installed_package_version(item);
                if (check.patches.empty()) {
                    message(ctx, N_("Check for update"), Tf("Sony lists no update for {1}.", {item.name}));
                    return;
                }
                const auto newer = store::updater::newer_patches(check.patches, installed);
                if (newer.empty()) {
                    message(ctx, N_("Check for update"), Tf("Up to date ({1})", {installed}));
                    return;
                }
                std::vector<MenuItem> rows;
                for (const auto& patch : newer) {
                    const Item update = store::updater::title_patch_item(item, patch);
                    rows.push_back({Tf("Update {1}", {patch.version}),
                                    [update, &ctx = ctx] {
                                        const StatusInfo st = full_status(ctx, update, ctx.store.downloads().snapshot());
                                        const bool told_by_title = st.status == Status::Installed || st.status == Status::UpdateAvailable;
                                        if (told_by_title && store::Downloads::file_state(update) == store::Downloads::FileState::Complete)
                                            return std::string(status_label(Status::Downloaded));
                                        if (told_by_title || st.status == Status::None) return size_text(update.size);
                                        return std::string(status_label(st.status));
                                    },
                                    [update, &ctx = ctx] {
                                        if (store::Downloads::file_state(update) == store::Downloads::FileState::Complete)
                                            run_install(ctx, store::package_path(update), update);
                                        else get_item_direct(ctx, update);
                                    },
                                    nullptr, true});
                }
                open_menu(ctx, N_("Updates from Sony"), std::move(rows),
                          Tf("For {1}. Install them in order, oldest first. Installed version: {2}.",
                             {item.name, installed.empty() ? std::string("-") : installed}));
            });
    }

    static store::MetadataResult with_saved_metadata(const Item& item, store::MetadataResult found) {
        if (found.problem.empty() && found.fields.size() > 0) found.saved = store::save_game_metadata(item, found.fields);
        return found;
    }

    void accept_metadata(store::MetadataResult& found, bool automatic) {
        metadata_busy_ = false;
        if (!found.problem.empty()) {
            if (!automatic) ctx.app.toast(found.problem);
            return;
        }
        if (found.fields.size() == 0) return;
        if (!found.saved) {
            if (!automatic) ctx.app.toast(N_("Could not save game information."));
            return;
        }
        store::apply_game_metadata(item_, found.fields);
        scroll_ = 0;
        ctx.store.catalog()->update_game_metadata(store::metadata_key(item_), found.fields);
        if (!automatic) ctx.app.toast(N_("Game information saved from the PlayStation Store."));
    }

    void auto_metadata() {
        if (!store::needs_game_metadata(item_)) return;
        const std::string key = store::metadata_key(item_) + ":" + item_.name;
        if (!metadata_attempts().insert(key).second) return;
        automatic_key_ = key;
        metadata_busy_ = true;
        const Item item = item_;
        lib::async<store::MetadataResult>(metadata_token_, [item] { return with_saved_metadata(item, store::auto_game_metadata(item)); },
            [this, key](store::MetadataResult& found) {
                automatic_key_.clear();
                if (found.retry_later) metadata_attempts().erase(key);
                accept_metadata(found, true);
            });
    }

    void find_metadata() {
        if (metadata_busy_) return;
        open_keyboard(ctx, N_("Find this game on the PlayStation Store"), store::game_metadata_query(item_.name), KeyboardKind::Text,
            [this, &ctx = ctx](const std::string& query) {
                if (lib::trim(query).empty()) return;
                metadata_busy_ = true;
                const Item item = item_;
                lib::async<store::MetadataSearch>(metadata_token_, [item, query] { return store::search_game_metadata(item, query); },
                    [this, &ctx = ctx](store::MetadataSearch& result) {
                        metadata_busy_ = false;
                        if (!result.problem.empty()) { ctx.app.toast(result.problem); return; }
                        std::vector<MenuItem> matches;
                        for (const auto& match : result.matches) {
                            matches.push_back({match.name + " - " + T(match.description), nullptr, [this, match] {
                                metadata_busy_ = true;
                                const auto item = item_;
                                lib::async<store::MetadataResult>(metadata_token_, [item, match] {
                                    return with_saved_metadata(item, store::fetch_game_metadata(item, match.id));
                                }, [this](store::MetadataResult& found) {
                                    accept_metadata(found, false);
                                });
                            }, nullptr});
                        }
                        open_menu(ctx, N_("Choose the matching game"), std::move(matches), N_("Check the name, console and title ID before selecting."));
                    });
            });
    }
    struct Action {
        std::string label;
        std::function<void()> run;
    };

    static std::string host_of(const std::string& url) {
        const size_t start = url.find("://");
        if (start == std::string::npos) return url;
        const size_t end = url.find('/', start + 3);
        return url.substr(start + 3, end == std::string::npos ? std::string::npos : end - start - 3);
    }

    std::vector<Action> actions() {
        std::vector<Action> out;
        const Item item = item_;
        const auto jobs = ctx.store.downloads().snapshot();
        const StatusInfo s = page_status(jobs);
        const std::string install_path = item_install_path(item, jobs);
        if (store::installation_uses_file(install_path)) {
            const auto attention = store::installation_progress(install_path).attention;
            if (attention == store::InstallAttention::None) {
                out.push_back({N_("Installing..."), [] {}});
                if (has_options()) out.push_back({N_("Options"), [this] { open_title_options(); }});
                return out;
            }
            out.push_back({N_("Resolve installation"), [install_path, item, &ctx = ctx] { open_install_recovery(ctx, install_path, item.name); }});
            if (attention != store::InstallAttention::ReleaseStalled) {
                if (has_options()) out.push_back({N_("Options"), [this] { open_title_options(); }});
                return out;
            }
        }
        const auto add_installed = [&ctx = ctx](std::vector<Action>& actions, const Item& item) {
            if (deleting().count(item.title_id)) return;
            if (const char* place = ctx.content.start_place(item))
                actions.push_back({N_("How to start"), [item, place, &ctx = ctx] {
                                       message(ctx, item.name, Tf("Start {1} from the XMB: open {2} and select it.", {item.name, T(place)}));
                                   }});
        };
        const auto add_delete = [&ctx = ctx](std::vector<Action>& actions, const Item& item, const std::string& install_path) {
            if (deleting().count(item.title_id) || !store::app_delete_problem(item).empty() ||
                store::installation_uses_file(install_path))
                return;
            actions.push_back({N_("Delete"), [item, &ctx = ctx] {
                                   confirm(ctx, Tf("Delete {1}?", {item.name}),
                                           Tf("Remove installed title {1}. Downloaded PKG files are kept.", {item.title_id}),
                                           item.category == Category::Games ? N_("Delete installed game") : N_("Delete installed app"),
                                           [item, &ctx = ctx] { delete_title(ctx, item); });
                               }});
        };
        if (s.status == Status::Downloading || s.status == Status::Queued) {
            out.push_back({N_("Pause"), [item, &ctx = ctx] {
                               ctx.store.downloads().pause(item.url);
                               ctx.app.toast(Tf("Paused {1}", {item.name}));
                           }});
            out.push_back({N_("Stop"), [item, &ctx = ctx] {
                               ctx.store.downloads().cancel(item.url);
                               ctx.app.toast(N_("Stopped. The file is kept to continue later."));
                           }});
        } else if (s.status == Status::Paused) {
            out.push_back({N_("Resume"), [item, &ctx = ctx] {
                               std::string problem;
                               ctx.app.toast(ctx.store.downloads().resume(item.url, &problem) ? Tf("Resuming {1}", {item.name}) : T(problem));
                           }});
            out.push_back({N_("Stop"), [item, &ctx = ctx] {
                               ctx.store.downloads().cancel(item.url);
                               ctx.app.toast(N_("Stopped. The file is kept to continue later."));
                           }});
        } else if (s.status == Status::Downloaded) {
            out.push_back({install_label(ctx), [item, &ctx = ctx] { run_install(ctx, store::package_path(item), item); }});
            if (store::is_installed_version(item)) {
                add_installed(out, item);
                add_delete(out, item, install_path);
            }
        } else if (s.status == Status::InXmb && ctx.content.caps().pending_tasks) {
            out.push_back({N_("How to install"), [item, &ctx = ctx] {
                               show_install_help(ctx, item);
                           }});
        } else if (s.status == Status::InXmbDownload && ctx.content.caps().pending_tasks) {
            out.push_back({N_("Where is it?"), [item, &ctx = ctx] {
                               ctx.app.toast(Tf("{1} is in the XMB's downloads. Restart the PS3 to start it; once downloaded "
                                              "it is listed to install in {2}.",
                                              {item.name, T(ctx.content.strings().pending_place)}));
                           }});

        } else {
            const bool partial = s.status == Status::Partial;
            const bool installed = s.status == Status::Installed || s.status == Status::UpdateAvailable;
            if (installed) add_installed(out, item);
            if (s.status != Status::Installed) {
                out.push_back({partial ? N_("Continue download")
                               : s.status == Status::UpdateAvailable ? N_("Download update") : N_("Download"),
                               [item, &ctx = ctx] { get_item_direct(ctx, item); }});
                if (!partial && ctx.content.caps().background_download &&
                    ctx.content.background_download_problem(item).empty())
                    out.push_back({background_busy_ ? N_("Adding...") : N_("Download in background"), [this, item, &ctx = ctx] {
                                       if (background_busy_) return;
                                       confirm(ctx, N_("Download in background?"),
                                           Tf("The PS3's own Download Manager downloads {1}. It only starts after you "
                                              "restart the console: add it now, then restart the PS3 when it suits you.",
                                              {item.name}),
                                           N_("Add to downloads"), [this, item, &ctx = ctx] {
                                               if (background_busy_) return;
                                               background_busy_ = true;
                                               ctx.app.toast(Tf("Adding {1} to the XMB's downloads...", {item.name}));
                                               lib::async<store::InstallResult>(metadata_token_,
                                                   [item, &ctx = ctx] { return ctx.content.download_in_background(item); },
                                                   [this, &ctx = ctx](store::InstallResult& result) {
                                                       background_busy_ = false;
                                                       forget_file_states();
                                                       if (result.ok) message(ctx, N_("Restart the PS3 to start the download"), result.message);
                                                       else ctx.app.toast(result.message);
                                                   });
                                           });
                                   }});
            }
            if (installed) add_delete(out, item, install_path);

        }
        const store::ItemDetails& d = item.details();
        const size_t pictures = d.screenshots.size() + d.artwork.size();
        if (pictures)
            out.push_back({Tf("Pictures ({1})", {std::to_string(pictures)}), [item, &ctx = ctx] {
                               ctx.app.push(std::make_unique<GalleryScreen>(ctx, item, 0));
                           }});
        const std::vector<int> indexes = version_indexes();
        if (!indexes.empty()) {
            const Category category = item.category;
            out.push_back({Tf("Versions ({1})", {std::to_string(indexes.size())}), [item, category, indexes, &ctx = ctx] {
                               const auto cat = ctx.store.catalog();
                               const auto& items = cat->items(category);
                               std::vector<MenuItem> rows;
                               for (int index : indexes) {
                                   if (index >= (int)items.size()) continue;
                                   const Item v = index < 0 ? item : items[index];
                                   std::string label = v.name + "  \xC2\xB7  " + v.title_id;
                                   if (!v.release.empty()) label += "  \xC2\xB7  " + v.release;
                                   rows.push_back({label,
                                                   [v, &ctx = ctx] {
                                                       Status st = full_status(ctx, v, ctx.store.downloads().snapshot()).status;
                                                       if (st == Status::Installed && !store::is_installed_version(v)) st = Status::None;
                                                       const std::string size = size_text(v.size);
                                                       if (st == Status::None) return size;
                                                       return std::string(status_label(st)) + (size.empty() ? "" : "  \xC2\xB7  " + size);
                                                   },
                                                   v.url == item.url ? std::function<void()>([] {})
                                                             : std::function<void()>([v, &ctx = ctx] {
                                                                   ctx.app.push(make_details_screen(ctx, v));
                                                               }),
                                                   nullptr});
                               }
                               open_menu(ctx, N_("Versions"), std::move(rows),
                                         N_("The same game, listed more than once. The first is shown in the store."));
                           }});
        }
        if (has_options()) out.push_back({N_("Options"), [this] { open_title_options(); }});
        if (item.category != Category::Updates && item.category != Category::DLC) {
            const std::vector<Item> extras = related(ctx, item);
            if (!extras.empty())
                out.push_back({Tf("Updates & add-ons ({1})", {std::to_string(extras.size())}), [item, extras, &ctx = ctx] {
                                   std::vector<MenuItem> rows;
                                   for (const Item& extra : extras) {
                                       const bool update = extra.category == Category::Updates;
                                       std::string label = update ? Tf("Update {1}", {version_text(extra)}) : extra.name;
                                       if (update && version_text(extra).empty()) label = extra.name;
                                       rows.push_back({label,
                                                       [extra, &ctx = ctx] {
                                                           const StatusInfo st = full_status(ctx, extra, ctx.store.downloads().snapshot());
                                                           return st.status == Status::None ? size_text(extra.size)
                                                                                           : std::string(status_label(st.status));
                                                       },
                                                       [extra, &ctx = ctx] {
                                                           if (store::Downloads::file_state(extra) == store::Downloads::FileState::Complete)
                                                               run_install(ctx, store::package_path(extra), extra);
                                                           else get_item_direct(ctx, extra);
                                                       },
                                                       nullptr, true});
                                   }
                                   open_menu(ctx, N_("Updates & add-ons"), std::move(rows),
                                             Tf("For {1}. Install the game first, then its update, then add-ons. Official "
                                                "updates from Sony cannot be installed over this kind of package.", {item.name}));
                               }});
        }
        return out;
    }

    static std::vector<Item> related(const Context& ctx, const Item& item) {
        std::vector<Item> out;
        const auto cat = ctx.store.catalog();
        if (!cat->loaded() || item.title_id.empty()) return out;
        for (Category c : {Category::Updates, Category::DLC})
            for (const Item& it : cat->items(c))
                if (it.title_id == item.title_id && it.url != item.url) out.push_back(it);
        std::stable_sort(out.begin(), out.end(), [](const Item& a, const Item& b) {
            if (a.category != b.category) return a.category == Category::Updates;
            if (a.category == Category::Updates) return lib::natural_less(b.version, a.version);
            return lib::natural_less(lib::lower(a.name), lib::lower(b.name));
        });
        return out;
    }

    Item item_;
    int focus_ = 0;
    Backdrop backdrop_;
};

}

std::unique_ptr<Screen> make_details_screen(const Context& ctx, const Item& item) {
    return std::make_unique<DetailsScreen>(ctx, item);
}

}
