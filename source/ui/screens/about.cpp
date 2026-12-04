#include "ui/screens/common.h"
#include "ui/sound.h"

#include "core/i18n.h"

#ifdef LIB_VERSION
#define LIB_VERSION_STR LIB_VERSION
#else
#define LIB_VERSION_STR "dev"
#endif

namespace ui {
using namespace detail;

struct AboutPage { std::string title, text; };

std::vector<AboutPage> changelog_pages(const Context& ctx) {
    std::vector<AboutPage> pages;
    std::string text;
    if (!lib::read_file(lib::join_path(ctx.storage().assets_root(), "changelog.txt"), text, 1 << 20)) return pages;
    for (const std::string& raw : lib::split(lib::replace_all(text, "\r", ""), '\n')) {
        const std::string line = lib::trim(raw);
        if (lib::starts_with(line, "# ")) {
            pages.push_back({Tf("What's new in {1}", {lib::trim(line.substr(2))}), ""});
        } else if (!pages.empty() && !line.empty()) {
            pages.back().text += (pages.back().text.empty() ? "" : "\n") + line;
        }
    }
    return pages;
}

class AboutScreen : public Screen {
public:
    explicit AboutScreen(const Context& context) : Screen(context) {
        const content::Backend& backend = ctx.content;
        pages_.push_back({T("About PKG Manager"), backend.about(LIB_VERSION_STR)});
        for (auto& page : changelog_pages(ctx)) pages_.push_back(std::move(page));
        pages_.push_back({T("Credits"), backend.credits()});
    }

    std::vector<Hint> hints() const override {
        std::vector<Hint> out{{kCircle, N_("Back")}};
        if (pages_.size() > 1) out.push_back({kLeft | kRight, N_("Page")});
        if (max_scroll_ > 0) out.push_back({kUp | kDown, N_("Scroll")});
        return out;
    }

    void update(const Input& in) override {
        if (in.press(kCircle)) { ctx.app.pop(); return; }
        const int n = (int)pages_.size();
        const int before = page_;
        if ((in.repeat(kLeft) || in.repeat(kL1)) && page_ > 0) --page_;
        if ((in.repeat(kRight) || in.repeat(kR1)) && page_ < n - 1) ++page_;
        if (page_ != before) {
            scroll_ = 0;
            sound(Sfx::Move);
        }
        if (in.repeat(kUp)) scroll_ = std::max(0, scroll_ - 64);
        if (in.repeat(kDown)) scroll_ = std::min(max_scroll_, scroll_ + 64);
    }

    void draw(Canvas& c) override {
        const Theme& t = theme();
        const AboutPage& page = pages_[page_];
        const Metrics& m = ctx.metrics;
        const int x = m.margin_x, w = m.content_w, title_y = m.content_top, body = m.body_px;
        gfx::draw_text(c, Face::SansBold, 40, x, title_y, page.title, t.text);
        const std::string where = Tf("{1} of {2}", {std::to_string(page_ + 1), std::to_string(pages_.size())});
        const int ww = gfx::text_width(Face::Sans, m.small_px, where);
        gfx::draw_text(c, Face::Sans, m.small_px, x + w - ww, title_y + 12, where, t.muted);
        const int dots_w = (int)pages_.size() * 22;
        for (int i = 0; i < (int)pages_.size(); ++i)
            c.fill_circle(x + w - ww - 30 - dots_w + i * 22 + 7, title_y + 26, i == page_ ? 7 : 5,
                          i == page_ ? t.accent : gfx::with_alpha(t.text, 70));
        const int top = m.about_top, bottom = m.footer_top - 16;
        c.fill_rounded({x - 8, top - 16, w + 16, bottom - top + 24}, 18, gfx::with_alpha(t.surface, 190));
        c.push_clip({x, top, w, bottom - top});
        int y = top - scroll_;
        const int line_h = std::max(1, gfx::font_metrics(Face::Sans, body).line_height);
        for (const std::string& line : lib::split(page.text, '\n')) {
            if (lib::starts_with(line, "- ")) {
                gfx::draw_text(c, Face::SansBold, body, x + 20, y, "\xE2\x80\xA2", t.accent);
                y += gfx::draw_wrapped(c, Face::Sans, body, x + 54, y, w - 74, line.substr(2), t.text) + line_h / 3;
            } else {
                y += gfx::draw_wrapped(c, Face::Sans, body, x + 20, y, w - 40, line, t.text) + line_h / 2;
            }
        }
        c.pop_clip();
        max_scroll_ = std::max(0, y + scroll_ - bottom + 24);
        scroll_ = std::min(scroll_, max_scroll_);
    }

private:
    std::vector<AboutPage> pages_;
    int page_ = 0, scroll_ = 0, max_scroll_ = 0;
};

namespace detail {
std::unique_ptr<Screen> make_about_screen(const Context& ctx) { return std::make_unique<AboutScreen>(ctx); }
}

}
