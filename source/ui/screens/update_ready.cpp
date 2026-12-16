#include "ui/screens/common.h"
#include "ui/sound.h"

#include "core/i18n.h"

namespace ui {
using namespace detail;

namespace {

// Shown once a new version of PKG Manager is downloaded: what changed, in English as the release notes
// are published, and where the XMB keeps the package to install it.
class UpdateReadyScreen : public Screen {
public:
    explicit UpdateReadyScreen(const Context& context) : Screen(context) {
        auto& updater = ctx.store.updater();
        const std::string version = updater.available_version();
        for (const std::string& line : lib::split(updater.changelog(), '\n'))
            if (!lib::trim(line).empty()) changes_.push_back(lib::trim(line));
        changes_title_ = changes_.empty() ? "PKG Manager " + version : Tf("What's new in {1}", {"PKG Manager " + version});
        if (updater.queued()) {
            const Item self = updater.self_item();
            how_title_ = Tf("How to install {1}", {self.name});
            how_ = install_steps(ctx, self);
        } else {
            how_title_ = T("Update ready");
            how_ = Tf("PKG Manager {1} is saved to {2}. Close PKG Manager, then install it from {3}.",
                      {version, ctx.content.update_source().file, ctx.content.strings().update_installer});
        }
    }

    bool overlay() const override { return true; }

    std::vector<Hint> hints() const override {
        std::vector<Hint> out{{kCross, N_("OK")}, {kTriangle, N_("Quit")}};
        if (max_scroll_ > 0) out.push_back({kUp | kDown, N_("Scroll")});
        return out;
    }

    void update(const Input& in) override {
        if (in.press(kCross) || in.press(kCircle)) {
            ctx.app.pop();
            return;
        }
        if (in.press(kTriangle)) {
            ctx.app.quit();
            return;
        }
        const int step = gfx::font_metrics(Face::Sans, ctx.metrics.small_px).line_height * 2;
        if (in.repeat(kUp)) scroll_ = std::max(0, scroll_ - step);
        if (in.repeat(kDown)) scroll_ = std::min(max_scroll_, scroll_ + step);
    }

    void draw(Canvas& c) override {
        const Theme& t = theme();
        const Metrics& m = ctx.metrics;
        c.fill({0, 0, c.width(), c.height()}, gfx::with_alpha(gfx::rgb(0x05070B), 210));
        const Rect panel{m.edge_x, m.menu_top, c.width() - 2 * m.edge_x, m.footer_top - 8 - m.menu_top};
        c.fill_rounded(panel, 18, t.surface);
        const int pad = m.edge_x, x = panel.x + pad, w = panel.w - 2 * pad;
        const int px = m.small_px, line = gfx::font_metrics(Face::Sans, px).line_height;
        const int head_line = gfx::font_metrics(Face::SansBold, m.head_px).line_height;

        std::vector<std::string> how;
        for (const std::string& paragraph : lib::split(how_, '\n')) {
            if (paragraph.empty()) continue;
            if (!how.empty()) how.push_back("");
            for (auto& l : gfx::wrap_text(Face::Sans, px, paragraph, w - 48)) how.push_back(std::move(l));
        }
        int box_h = 20 + line + 8 + 20;
        for (const auto& l : how) box_h += l.empty() ? line / 2 : line;
        const Rect box{x - 16, panel.bottom() - pad / 2 - box_h, w + 32, box_h};
        c.fill_rounded(box, 14, gfx::with_alpha(t.accent, 46));
        int by = box.y + 20;
        draw_ticker(c, Face::SansSemiBold, px, x + 8, by, w - 16, how_title_, t.text, false);
        by += line + 8;
        for (const auto& l : how) {
            if (l.empty()) { by += line / 2; continue; }
            gfx::draw_text(c, Face::Sans, px, x + 8, by, l, t.text);
            by += line;
        }

        int y = panel.y + pad / 2;
        draw_ticker(c, Face::SansBold, m.head_px, x, y, w, changes_title_, t.text, true);
        if (changes_.empty()) {
            max_scroll_ = 0;
            return;
        }
        y += head_line + 12;
        const int top = y, bottom = box.y - 16;
        c.push_clip({x, top, w + 8, bottom - top});
        int ly = top - scroll_;
        for (const std::string& change : changes_) {
            if (lib::starts_with(change, "- ")) {
                gfx::draw_text(c, Face::SansBold, px, x + 4, ly, "\xE2\x80\xA2", t.accent);
                ly += gfx::draw_wrapped(c, Face::Sans, px, x + 32, ly, w - 48, change.substr(2), t.text) + line / 3;
            } else {
                ly += gfx::draw_wrapped(c, Face::Sans, px, x, ly, w - 16, change, t.muted) + line / 3;
            }
        }
        c.pop_clip();
        const int total = ly + scroll_ - top, room = bottom - top;
        max_scroll_ = std::max(0, total - room);
        scroll_ = std::min(scroll_, max_scroll_);
        draw_scrollbar(c, {x + w + 4, top, 6, room}, scroll_, room, total);
    }

private:
    std::string changes_title_, how_title_, how_;
    std::vector<std::string> changes_;
    int scroll_ = 0, max_scroll_ = 0;
};

class UpdateDownloadScreen : public Screen {
public:
    explicit UpdateDownloadScreen(const Context& context) : Screen(context) {}

    bool overlay() const override { return true; }
    bool animating() const override { return true; }

    std::vector<Hint> hints() const override { return {{kCircle, N_("Close")}}; }

    void update(const Input& in) override {
        using S = store::updater::State;
        const S state = ctx.store.updater().state();
        if (in.press(kCircle) || (state != S::Downloading && state != S::Available)) {
            ctx.app.pop();
            if (state == S::Failed) ctx.app.toast(ctx.store.updater().error());
            return;
        }
        uint64_t done = 0, total = 0;
        ctx.store.updater().progress(done, total);
        done_ = done;
        total_ = total;
    }

    void draw(Canvas& c) override {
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
        draw_ticker(c, Face::SansBold, m.head_px, x, y, inner,
                    Tf("Downloading {1}", {"PKG Manager " + ctx.store.updater().available_version()}), t.text,
                    true);
        y += head_line + 28;
        const float value = total_ ? (float)done_ / (float)total_ : 0.0f;
        draw_progress(c, {x, y, inner, 12}, value);
        y += 12 + 20;
        const std::string amount = total_ ? std::to_string((int)(done_ * 100 / total_)) + "%  \xC2\xB7  " +
                                                lib::format_bytes(done_) + " / " + lib::format_bytes(total_)
                                          : lib::format_bytes(done_);
        gfx::draw_text(c, Face::Sans, m.body_px, x, y, amount, t.muted);
    }

private:
    uint64_t done_ = 0, total_ = 0;
};

}

void show_update_ready(const Context& ctx) { ctx.app.push(std::make_unique<UpdateReadyScreen>(ctx)); }

void show_update_download(const Context& ctx) { ctx.app.push(std::make_unique<UpdateDownloadScreen>(ctx)); }

}
