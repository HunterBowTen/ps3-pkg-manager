#include "ui/overlays.h"
#include "ui/i18n.h"

#include <algorithm>

#include "core/redraw.h"
#include "core/text.h"
#include "gfx/font.h"
#include "pal/services.h"
#include "ui/app.h"
#include "ui/sound.h"

namespace ui {

using gfx::Face;
using gfx::Rect;
using namespace pal::buttons;

namespace {

void dim(gfx::Canvas& c, int alpha = 170) { c.fill({0, 0, c.width(), c.height()}, gfx::with_alpha(gfx::rgb(0x05070B), alpha)); }

constexpr int kKeyRow = 16, kActionKeys = 1000, kExtraKey = 2000;

class KeyboardScreen : public Screen {
public:
    KeyboardScreen(const Context& context, std::string title, std::string text, KeyboardKind kind,
                   std::function<void(const std::string&)> done, std::vector<KeyboardExtra> extras)
        : Screen(context), title_(std::move(title)), text_(std::move(text)), kind_(kind), done_(std::move(done)),
          extras_(std::move(extras)) {
        cursor_ = text_.size();
    }

    bool overlay() const override { return true; }

    std::vector<Hint> hints() const override {
        if (ctx.services.input && ctx.services.input->labels().square)
            return {{kCircle, N_("Cancel")}, {kCross, N_("Done")}};
        return {{kCircle, N_("Cancel")}, {kStart, N_("Done")}, {kR2, N_("Letters / symbols")}, {kL1, N_("Cursor")},
                {kTriangle, N_("Caps")},  {kSquare, N_("Delete")}, {kCross, N_("Select")}};
    }

    bool point_at(int id) override {
        const auto& rows = layout();
        if (id >= kExtraKey && id < kExtraKey + (int)extras_.size()) {
            row_ = extra_row();
            extra_ = id - kExtraKey;
            return true;
        }
        if (id >= kActionKeys && id < kActionKeys + 5) {
            row_ = (int)rows.size();
            action_ = id - kActionKeys;
            return true;
        }
        const int r = id / kKeyRow, k = id % kKeyRow;
        if (id < 0 || r >= (int)rows.size() || k >= (int)rows[r].size()) return false;
        row_ = r;
        col_ = k;
        return true;
    }

    void update(const Input& in) override {
        if (pal::DevHooks* dev = ctx.dev()) {
            std::string typed;
            if (dev->take_typed_text(typed)) {
                text_ = typed;
                finish();
                return;
            }
            std::string keys;
            if (dev->take_typed_keys(keys)) {
                size_t run = 0;
                for (size_t i = 0; i <= keys.size(); ++i) {
                    if (i < keys.size() && keys[i] != '\b' && keys[i] != '\r') continue;
                    if (i > run) insert(keys.substr(run, i - run));
                    run = i + 1;
                    if (i == keys.size()) break;
                    if (keys[i] == '\b') backspace();
                    if (keys[i] == '\r') {
                        finish();
                        return;
                    }
                }
                sound(Sfx::Key);
                lib::request_redraw();
            }
        }
        if (in.press(kCircle)) {
            ctx.app.pop();
            return;
        }
        if (in.press(kStart)) {
            finish();
            return;
        }
        const auto& rows = layout();
        const int was_row = row_, was_col = col_, was_action = action_, was_extra = extra_;
        const int places = (int)rows.size() + (extras_.empty() ? 1 : 2);
        if (in.repeat(kUp)) row_ = (row_ + places - 1) % places;
        if (in.repeat(kDown)) row_ = (row_ + 1) % places;
        if (row_ < (int)rows.size()) {
            const int n = (int)rows[row_].size();
            if (in.repeat(kLeft)) col_ = (col_ + n - 1) % n;
            if (in.repeat(kRight)) col_ = (col_ + 1) % n;
            col_ = std::min(col_, n - 1);
        } else if (row_ == (int)rows.size()) {
            if (in.repeat(kLeft)) action_ = (action_ + 4) % 5;
            if (in.repeat(kRight)) action_ = (action_ + 1) % 5;
        } else {
            const int n = (int)extras_.size();
            if (in.repeat(kLeft)) extra_ = (extra_ + n - 1) % n;
            if (in.repeat(kRight)) extra_ = (extra_ + 1) % n;
        }
        if (row_ != was_row || col_ != was_col || action_ != was_action || extra_ != was_extra) sound(Sfx::Move);
        if (in.repeat(kL1) && cursor_ > 0) {
            do --cursor_;
            while (cursor_ > 0 && ((unsigned char)text_[cursor_] & 0xC0) == 0x80);
        }
        if (in.repeat(kR1) && cursor_ < text_.size()) {
            size_t i = cursor_;
            lib::utf8_next(text_, i);
            cursor_ = i;
        }
        if (in.repeat(kSquare)) {
            backspace();
            sound(Sfx::Key);
        }
        if (in.press(kTriangle)) toggle_caps();
        if (in.press(kR2)) symbols_ = !symbols_;
        if (in.press(kCross)) {
            if (row_ == extra_row()) {
                sound(Sfx::Key);
                run_extra();
                return;
            }
            if (row_ < (int)rows.size()) sound(Sfx::Key);
            if (row_ < (int)rows.size()) {
                std::string key = rows[row_][col_];
                if (shift_ && key.size() == 1) key[0] = (char)toupper((unsigned char)key[0]);
                insert(key);
                if (shift_ && !caps_) shift_ = false;
            } else {
                switch (action_) {
                    case 0: shift_ = !shift_; caps_ = false; break;
                    case 1: symbols_ = !symbols_; break;
                    case 2: insert(" "); break;
                    case 3: backspace(); break;
                    case 4: finish(); break;
                }
            }
        }
    }

    void draw(gfx::Canvas& c) override {
        const Theme& t = theme();
        const Metrics& m = ctx.metrics;
        dim(c);
        const int key = m.kb(100), key_h = m.kb(72), gap = m.kb(12), pad = m.kb(48);
        const int keys_top = m.kb(200);
        const int rows_h = ((int)layout().size() + 1) * (key_h + gap);
        const int h = keys_top + rows_h + m.kb(30);
        const int w = m.kb(1240), x = (c.width() - w) / 2, y = std::max(m.keyboard_top, (c.height() - h) / 2 - 20);
        c.fill_rounded({x, y, w, h}, 22, t.surface);
        gfx::draw_text(c, Face::SansSemiBold, m.kb(m.head_px), x + pad, y + m.kb(30), T(title_), t.text);
        Rect field{x + pad, y + m.kb(92), w - 2 * pad, key_h};
        if (!extras_.empty()) {
            const int epx = m.kb(26);
            const int most = m.kb(extras_.size() > 1 ? 260 : 360);
            std::vector<std::string> labels;
            for (const KeyboardExtra& e : extras_) {
                labels.push_back(gfx::ellipsize(Face::SansSemiBold, epx, T(e.label), most));
                field.w -= gfx::text_width(Face::SansSemiBold, epx, labels.back()) + m.kb(64) + gap;
            }
            int ex = field.right() + gap;
            for (int i = 0; i < (int)extras_.size(); ++i) {
                const int ew = gfx::text_width(Face::SansSemiBold, epx, labels[i]) + m.kb(64);
                const bool on = row_ == extra_row() && extra_ == i;
                const Rect k{ex, field.y, ew, key_h};
                ctx.app.add_target(k, kExtraKey + i);
                c.fill_rounded(k, 10, on ? t.accent : t.surface_hi);
                gfx::draw_text(c, Face::SansSemiBold, epx, k.x + m.kb(32), k.y + m.kb(18), labels[i], on ? t.accent_text : t.text);
                ex += ew + gap;
            }
        }
        c.fill_rounded(field, 12, t.bg);
        c.stroke_rounded(field, 12, 2, t.accent);
        std::string shown = text_;
        if (kind_ == KeyboardKind::Password) {
            shown.clear();
            for (size_t i = 0; i < text_.size();) {
                lib::utf8_next(text_, i);
                shown += "\xE2\x80\xA2";
            }
        }
        const size_t shown_cursor = kind_ == KeyboardKind::Password ? lib::utf8_prefix(shown, count_cp(text_.substr(0, cursor_))) : cursor_;
        const int px = m.kb(32);
        int before = gfx::text_width(Face::Sans, px, shown.substr(0, shown_cursor));
        const int avail = field.w - 40;
        const int shift_x = std::max(0, before - avail);
        c.push_clip({field.x + 16, field.y, field.w - 32, field.h});
        gfx::draw_text(c, Face::Sans, px, field.x + 20 - shift_x, field.y + m.kb(14), shown, t.text);
        c.fill({field.x + 20 - shift_x + before, field.y + m.kb(14), 3, m.kb(44)}, t.accent);
        c.pop_clip();

        const auto& rows = layout();
        int ky = y + keys_top;
        for (int r = 0; r < (int)rows.size(); ++r) {
            const int n = (int)rows[r].size();
            int kx = x + (w - (n * key + (n - 1) * gap)) / 2;
            for (int i = 0; i < n; ++i) {
                const bool on = r == row_ && i == col_;
                const Rect k{kx, ky, key, key_h};
                ctx.app.add_target(k, r * kKeyRow + i);
                c.fill_rounded(k, 10, on ? t.accent : t.surface_hi);
                std::string label = rows[r][i];
                if (shift_ && label.size() == 1) label[0] = (char)toupper((unsigned char)label[0]);
                const int kpx = m.kb(label.size() > 2 ? 22 : 30);
                const int lw = gfx::text_width(Face::SansSemiBold, kpx, label);
                gfx::draw_text(c, Face::SansSemiBold, kpx, kx + (key - lw) / 2,
                               ky + (key_h - gfx::font_metrics(Face::SansSemiBold, kpx).line_height) / 2, label,
                               on ? t.accent_text : t.text);
                kx += key + gap;
            }
            ky += key_h + gap;
        }
        static const char* kActions[] = {N_("Shift"), N_("Symbols"), N_("Space"), N_("Delete"), N_("Done")};
        static const int kWidths[] = {170, 190, 380, 170, 190};
        int total = 0;
        for (int wv : kWidths) total += m.kb(wv) + gap;
        int ax = x + (w - total + gap) / 2;
        const int apx = m.kb(26);
        for (int i = 0; i < 5; ++i) {
            const bool on = row_ == (int)rows.size() && action_ == i;
            const bool lit = (i == 0 && shift_) || (i == 1 && symbols_);
            const int aw = m.kb(kWidths[i]);
            const Rect k{ax, ky, aw, key_h};
            ctx.app.add_target(k, kActionKeys + i);
            c.fill_rounded(k, 10, on ? t.accent : lit ? gfx::mix(t.surface_hi, t.accent, 90) : t.surface_hi);
            const char* label = T(kActions[i]);
            const int lw = gfx::text_width(Face::SansSemiBold, apx, label);
            gfx::draw_text(c, Face::SansSemiBold, apx, ax + (aw - lw) / 2, ky + m.kb(18), label,
                           on ? t.accent_text : t.text);
            ax += aw + gap;
        }
    }

private:
    static size_t count_cp(const std::string& s) {
        size_t n = 0;
        for (size_t i = 0; i < s.size();) {
            lib::utf8_next(s, i);
            ++n;
        }
        return n;
    }

    const std::vector<std::vector<std::string>>& layout() const {
        static const std::vector<std::vector<std::string>> text = {
            {"1", "2", "3", "4", "5", "6", "7", "8", "9", "0"},
            {"q", "w", "e", "r", "t", "y", "u", "i", "o", "p"},
            {"a", "s", "d", "f", "g", "h", "j", "k", "l", "'"},
            {"z", "x", "c", "v", "b", "n", "m", ",", ".", "-"}};
        static const std::vector<std::vector<std::string>> url = {
            {"1", "2", "3", "4", "5", "6", "7", "8", "9", "0"},
            {"q", "w", "e", "r", "t", "y", "u", "i", "o", "p"},
            {"a", "s", "d", "f", "g", "h", "j", "k", "l", ":"},
            {"z", "x", "c", "v", "b", "n", "m", ".", "/", "-"},
            {"http://", "https://", ".local", ":8080", ":8083", "_"}};
        static const std::vector<std::vector<std::string>> symbols = {
            {"!", "@", "#", "$", "%", "^", "&", "*", "(", ")"},
            {"/", ":", ";", "_", "=", "+", "?", "~", "\\", "|"},
            {"[", "]", "{", "}", "<", ">", "\"", "`", "\xE2\x82\xAC", "\xC2\xA3"},
            {"\xC3\xA9", "\xC3\xA8", "\xC3\xA0", "\xC3\xBC", "\xC3\xB6", "\xC3\xA4", "\xC3\xB1", "\xC3\xA7", "\xC3\x9F", "\xC3\xB8"}};
        if (symbols_) return symbols;
        return kind_ == KeyboardKind::Url ? url : text;
    }

    void insert(const std::string& s) {
        text_.insert(cursor_, s);
        cursor_ += s.size();
    }

    void toggle_caps() {
        caps_ = !caps_;
        shift_ = caps_;
    }

    void backspace() {
        if (cursor_ == 0) return;
        size_t start = cursor_ - 1;
        while (start > 0 && ((unsigned char)text_[start] & 0xC0) == 0x80) --start;
        text_.erase(start, cursor_ - start);
        cursor_ = start;
    }

    int extra_row() const { return extras_.empty() ? -1 : (int)layout().size() + 1; }

    void run_extra() {
        auto run = extras_[extra_].run;
        const std::string text = text_;
        ctx.app.pop();
        run(text);
    }

    void finish() {
        auto done = done_;
        const std::string text = text_;
        ctx.app.pop();
        if (done) done(text);
    }

    std::string title_, text_;
    KeyboardKind kind_;
    std::function<void(const std::string&)> done_;
    std::vector<KeyboardExtra> extras_;
    int extra_ = 0;
    size_t cursor_ = 0;
    int row_ = 1, col_ = 0, action_ = 4;
    bool shift_ = false, caps_ = false, symbols_ = false;
};

class MenuScreen : public Screen {
public:
    MenuScreen(const Context& context, std::string title, std::vector<MenuItem> items, std::string subtitle, int focus)
        : Screen(context), title_(std::move(title)), subtitle_(std::move(subtitle)), items_(std::move(items)) {
        nav_.index = std::max(0, focus);
        settle(rows(), 1);
    }

    bool overlay() const override { return true; }

    std::vector<Hint> hints() const override {
        std::vector<Hint> h = {{kCircle, N_("Close")}};
        const MenuItem* item = focused(rows());
        if (item && item->adjust) h.push_back({kLeft | kRight, N_("Change")});
        else if (item) h.push_back({kCross, N_("Select")});
        return h;
    }

    bool point_at(int id) override {
        const auto shown = rows();
        if (id < 0 || id >= (int)shown.size() || items_[shown[id]].heading) return false;
        nav_.index = id;
        nav_.clamp((int)shown.size(), visible());
        return true;
    }
    bool click(int id, int x, int) override {
        if (!point_at(id)) return false;
        MenuItem& item = items_[rows()[nav_.index]];
        if (item.activate || !item.adjust || !item.value) return false;
        const Metrics& m = ctx.metrics;
        const std::string v = "\xE2\x80\xB9  " + std::string(T(item.value())) + "  \xE2\x80\xBA";
        const int right = m.w - 32 - 28, vw = gfx::text_width(Face::SansSemiBold, m.body_px, v);
        item.adjust(x >= right - vw && x < right - vw / 2 ? -1 : 1);
        return true;
    }

    void update(const Input& in) override {
        auto shown = rows();
        const int before = nav_.index;
        nav_.update(in, (int)shown.size(), visible(), false);
        if (nav_.index != before) settle(shown, in.repeat(kUp) ? -1 : 1, in.press(kUp) || in.press(kDown) ? -1 : before);
        else settle(shown, 1);
        if (in.press(kCircle) || in.press(kTriangle)) {
            ctx.app.pop();
            return;
        }
        MenuItem* found = focused(shown);
        if (!found) return;
        MenuItem& item = *found;
        if (item.disabled && item.disabled()) return;
        if (item.adjust) {
            if (in.repeat(kLeft)) item.adjust(-1);
            if (in.repeat(kRight)) item.adjust(1);
            if (in.repeat(kLeft) || in.repeat(kRight)) sound(Sfx::Adjust);
        }
        if (in.press(kCross)) {
            if (item.activate) {
                auto action = item.activate;
                if (!item.stay_open) ctx.app.pop();
                action();
            } else if (item.adjust) {
                item.adjust(1);
            }
        }
    }

    void draw(gfx::Canvas& c) override {
        const Theme& t = theme();
        const Metrics& m = ctx.metrics;
        const auto shown = rows();
        settle(shown, -1);
        dim(c, 140);
        const int w = m.menu_w, x = c.width() - w;
        c.fill({x, 0, w, c.height()}, t.surface);
        int y = m.menu_top;
        draw_ticker(c, Face::SansBold, 40, x + 56, y, w - 112, T(title_), t.text, true);
        y += 64;
        if (!subtitle_.empty()) {
            y += gfx::draw_wrapped(c, Face::Sans, m.small_px, x + 56, y, w - 112, T(subtitle_), t.muted, subtitle_lines()) + 10;
        }
        y += 20;
        const int row_h = m.menu_row_h, body = m.body_px;
        const int count = (int)shown.size();
        for (int i = nav_.top; i < std::min(count, nav_.top + visible()); ++i) {
            const MenuItem& item = items_[shown[i]];
            const Rect r{x + 32, y, w - 64, row_h - 10};
            if (item.heading) {
                const int hy = r.bottom() - gfx::font_metrics(Face::SansSemiBold, m.small_px).line_height - 2;
                draw_ticker(c, Face::SansSemiBold, m.small_px, r.x + 28, hy, r.w - 56, T(item.label), t.faint, false);
                y += row_h;
                continue;
            }
            const bool on = i == nav_.index;
            const bool off = item.disabled && item.disabled();
            ctx.app.add_target(r, i);
            if (on) c.fill_rounded(r, 12, off ? gfx::with_alpha(t.text, 30) : t.accent);
            const gfx::Color fg = off ? t.faint : on ? t.accent_text : item.destructive ? t.error : t.text;
            const int ty = r.y + (r.h - gfx::font_metrics(Face::Sans, body).line_height) / 2;
            std::string value = item.value ? std::string(T(item.value())) : std::string();
            if (!value.empty()) value = gfx::ellipsize(Face::SansSemiBold, body, value, (r.w - 56) * 11 / 20);
            if (item.adjust && !value.empty()) value = "\xE2\x80\xB9  " + value + "  \xE2\x80\xBA";
            else if (item.submenu) value += value.empty() ? "\xE2\x80\xBA" : "  \xE2\x80\xBA";
            const int vw = value.empty() ? 0 : gfx::text_width(Face::SansSemiBold, body, value);
            const int label_w = value.empty() ? r.w - 56 : std::min(r.w - m.menu_value_w, r.w - 56 - vw - 24);
            draw_ticker(c, Face::Sans, body, r.x + 28, ty, label_w, T(item.label), fg, on);
            if (!value.empty()) {
                gfx::draw_text(c, Face::SansSemiBold, body, r.right() - 28 - vw, ty, value, on ? t.accent_text : t.muted);
            }
            y += row_h;
        }
        const int track_top = m.menu_top + 150;
        draw_scrollbar(c, {c.width() - 20, track_top, 8, m.footer_top - 36 - track_top}, nav_.top, visible(), count);
    }

private:
    std::vector<int> rows() const {
        std::vector<int> r;
        for (int i = 0; i < (int)items_.size(); ++i)
            if (!items_[i].shown || items_[i].shown()) r.push_back(i);
        return r;
    }
    MenuItem* focused(const std::vector<int>& shown) {
        if (nav_.index < 0 || nav_.index >= (int)shown.size() || items_[shown[nav_.index]].heading) return nullptr;
        return &items_[shown[nav_.index]];
    }
    const MenuItem* focused(const std::vector<int>& shown) const {
        return const_cast<MenuScreen*>(this)->focused(shown);
    }
    // Keeps the focus off headings: steps past them in the direction of travel, without wrapping unless
    // `back_to` is negative, and keeps a section's heading in view above its first row.
    void settle(const std::vector<int>& shown, int dir, int back_to = -1) const {
        const int n = (int)shown.size();
        if (n == 0) return;
        nav_.index = std::max(0, std::min(nav_.index, n - 1));
        for (int step = 0; step < n && items_[shown[nav_.index]].heading; ++step) {
            int next = nav_.index + dir;
            if (next < 0 || next >= n) {
                if (back_to >= 0) { next = back_to; dir = -dir; }
                else next = (next + n) % n;
            }
            nav_.index = next;
        }
        nav_.clamp(n, visible());
        if (nav_.top > 0 && nav_.top == nav_.index && items_[shown[nav_.top - 1]].heading) --nav_.top;
    }
    int subtitle_lines() const {
        if (subtitle_.empty()) return 0;
        const Metrics& m = ctx.metrics;
        const int line = gfx::font_metrics(Face::Sans, m.small_px).line_height;
        const int room = m.footer_top - 20 - (m.menu_top + 94) - std::min((int)rows().size(), 4) * m.menu_row_h;
        const int wanted = (int)gfx::wrap_text(Face::Sans, m.small_px, T(subtitle_), m.menu_w - 112).size();
        return std::max(3, std::min(wanted, room / std::max(1, line)));
    }
    int visible() const {
        const Metrics& m = ctx.metrics;
        int y = m.menu_top + 64 + 20;
        if (!subtitle_.empty()) y += subtitle_lines() * gfx::font_metrics(Face::Sans, m.small_px).line_height + 10;
        return std::max(1, (m.footer_top - 10 - y) / m.menu_row_h);
    }

    std::string title_, subtitle_;
    std::vector<MenuItem> items_;
    mutable ListNav nav_;
};

}

void open_keyboard(const Context& ctx, const std::string& title, const std::string& initial, KeyboardKind kind,
                   std::function<void(const std::string&)> done, std::vector<KeyboardExtra> extras) {
    ctx.app.push(std::make_unique<KeyboardScreen>(ctx, title, initial, kind, std::move(done), std::move(extras)));
}

void open_menu(const Context& ctx, const std::string& title, std::vector<MenuItem> items, const std::string& subtitle,
               int focus) {
    ctx.app.push(std::make_unique<MenuScreen>(ctx, title, std::move(items), subtitle, focus));
}

namespace {

class StartupReportScreen : public Screen {
public:
    StartupReportScreen(const Context& context, std::string step, std::string version, std::vector<std::string> lines)
        : Screen(context), step_(std::move(step)), version_(std::move(version)), lines_(std::move(lines)) {}

    bool overlay() const override { return true; }
    bool keep_on_root_change() const override { return true; }
    std::vector<Hint> hints() const override { return {{kCross, N_("Continue")}}; }

    void update(const Input& in) override {
        if (in.press(kCross) || in.press(kCircle)) ctx.app.pop();
    }

    void draw(gfx::Canvas& c) override {
        const Theme& t = theme();
        const Metrics& m = ctx.metrics;
        dim(c, 235);
        const int x = 80, w = c.width() - 160;
        const int small_line = gfx::font_metrics(Face::Sans, m.small_px).line_height;
        const int body_line = gfx::font_metrics(Face::Sans, m.body_px).line_height;
        int y = m.menu_top;
        c.fill_rounded({x - 32, y - 28, w + 64, m.footer_top - 24 - (y - 28)}, 16, t.surface);
        y += gfx::draw_wrapped(c, Face::SansBold, m.head_px, x, y, w,
                               "PKG Manager did not finish starting last time", t.error, 2) + 18;
        gfx::draw_text(c, Face::Sans, m.body_px, x, y, "It stopped at: " + step_, t.text);
        y += body_line;
        gfx::draw_text(c, Face::Sans, m.body_px, x, y, "PKG Manager " + version_, t.text);
        y += body_line + 16;
        if (!lines_.empty()) {
            gfx::draw_text(c, Face::Sans, m.small_px, x, y, "The last lines of its log:", t.muted);
            y += small_line + 4;
            const int trace_px = std::max(14, m.small_px * 3 / 4);
            const int trace_line = gfx::font_metrics(Face::Sans, trace_px).line_height;
            const int room = std::max(1, (m.footer_top - 130 - y) / std::max(1, trace_line));
            const size_t first = lines_.size() > (size_t)room ? lines_.size() - room : 0;
            for (size_t i = first; i < lines_.size(); ++i) {
                draw_ticker(c, Face::Sans, trace_px, x + 16, y, w - 16, lines_[i], t.text, false);
                y += trace_line;
            }
            y += 16;
        }
        gfx::draw_wrapped(c, Face::Sans, m.small_px, x, std::max(y, m.footer_top - 130), w,
                          "If this keeps happening, take a photo of this screen and add it to a bug report on GitHub.",
                          t.muted, 3);
    }

private:
    std::string step_, version_;
    std::vector<std::string> lines_;
};

}

void offer_update(const Context& ctx) {
    const std::string where = std::string(ctx.content.update_source().file);
    const std::string installer = ctx.content.strings().update_installer;
    open_menu(ctx, N_("Update available"),
              {{N_("Download"), nullptr, [&ctx = ctx] {
                   ctx.store.updater().download();
                   show_update_download(ctx);
               }, nullptr},
               {N_("Not now"), nullptr, [] {}, nullptr}},
              "PKG Manager " + ctx.store.updater().available_version() + ". " +
              Tf("It is saved to {1} and checked. Then close PKG Manager and install it from {2}. PKG Manager does not "
                 "install its own updates.", {where, installer}));
}

void show_startup_report(const Context& ctx, const std::string& step, const std::string& version,
                         std::vector<std::string> log_lines) {
    ctx.app.push(std::make_unique<StartupReportScreen>(ctx, step, version, std::move(log_lines)));
}

void confirm(const Context& ctx, const std::string& title, const std::string& message, const std::string& yes_label,
             std::function<void()> yes) {
    std::vector<MenuItem> items;
    items.push_back({N_("Cancel"), nullptr, [] {}, nullptr});
    MenuItem ok{yes_label, nullptr, std::move(yes), nullptr};
    ok.destructive = true;
    items.push_back(std::move(ok));
    open_menu(ctx, title, std::move(items), message);
}

}
