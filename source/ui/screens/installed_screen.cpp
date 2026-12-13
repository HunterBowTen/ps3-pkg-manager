#include "ui/screens/common.h"

#include <algorithm>
#include <map>

#include "core/fs.h"
#include "core/i18n.h"
#include "core/text.h"
#include "core/worker.h"
#include "store/sfo.h"

namespace ui {
using namespace detail;

namespace {

struct Title {
    std::string id, name, version, icon, dir;
};

std::vector<Title> read_titles(const std::string& root, const std::set<std::string>& ids) {
    std::vector<Title> out;
    for (const std::string& id : ids) {
        Title t;
        t.id = id;
        t.dir = lib::join_path(root, "game/" + id);
        std::string sfo;
        lib::read_file(lib::join_path(t.dir, "PARAM.SFO"), sfo, 1 << 20);
        t.name = store::sfo_string(sfo, "TITLE");
        std::replace(t.name.begin(), t.name.end(), '\n', ' ');
        if (t.name.empty()) t.name = id;
        t.version = store::sfo_string(sfo, "APP_VER");
        if (t.version.empty()) t.version = store::sfo_string(sfo, "VERSION");
        const std::string icon = lib::join_path(t.dir, "ICON0.PNG");
        if (lib::file_exists(icon)) t.icon = icon;
        out.push_back(std::move(t));
    }
    std::sort(out.begin(), out.end(), [](const Title& a, const Title& b) {
        const std::string x = lib::lower(a.name), y = lib::lower(b.name);
        return x != y ? x < y : a.id < b.id;
    });
    return out;
}

uint64_t folder_size(const std::string& dir, const lib::CancelToken& stop, int depth = 0) {
    if (*stop || depth > 16) return 0;
    std::vector<lib::DirEntry> entries;
    if (!lib::list_dir(dir, entries, true)) return 0;
    uint64_t total = 0;
    for (const auto& e : entries) {
        if (*stop) break;
        if (e.name == "." || e.name == "..") continue;
        if (e.is_dir) total += folder_size(lib::join_path(dir, e.name), stop, depth + 1);
        else total += e.size;
    }
    return total;
}

std::map<std::string, uint64_t> g_sizes;
uint32_t g_sizes_generation = 0;

}

class InstalledScreen : public Screen {
public:
    InstalledScreen(const Context& context, int tab) : Screen(context), tab_(tab) { load(); }

    int tab() const override { return tab_; }
    bool animating() const override { return loading_ || sizing_; }
    void resumed() override { load(); }
    std::string subject() const override { return rows_.empty() ? "" : rows_[nav_.index].name; }

    std::vector<Hint> hints() const override {
        std::vector<Hint> h = {{kCircle, N_("Back")}};
        if (!rows_.empty() && ctx.content.launchable(item_of(rows_[nav_.index]))) h.push_back({kCross, N_("Launch")});
        return h;
    }

    bool point_at(int id) override {
        if (id < 0 || id >= (int)rows_.size()) return false;
        nav_.index = id;
        nav_.clamp((int)rows_.size(), ctx.metrics.download_rows);
        return true;
    }

    void update(const Input& in) override {
        if (in.press(kCircle)) {
            ctx.app.switch_tab(0);
            return;
        }
        if (!loading_ && generation_ != store::installed_generation()) load();
        if (rows_.empty()) return;
        nav_.update(in, (int)rows_.size(), ctx.metrics.download_rows, false);
        if (!in.press(kCross)) return;
        const Item item = item_of(rows_[nav_.index]);
        const auto start = [item, &ctx = ctx] { ctx.app.toast(ctx.content.launch(item).message); };
        if (ctx.content.launchable(item) && ctx.store.downloads().active() > 0)
            confirm(ctx, Tf("Launch {1}?", {item.name}),
                    N_("The console closes PKG Manager to run it. The queue is saved: the running "
                       "download comes back paused, ready to resume, the next time PKG Manager is opened."),
                    N_("Launch"), start);
        else start();
    }

    void draw(Canvas& c) override {
        const Theme& t = theme();
        const Metrics& m = ctx.metrics;
        const int visible = m.download_rows, row_h = m.download_row_h;
        const int tw = gfx::draw_text(c, Face::SansBold, 40, m.margin_x, m.content_top, T("Installed"), t.text);
        if (!loading_ || !rows_.empty())
            gfx::draw_text(c, Face::Sans, m.small_px, m.margin_x + tw + 24, m.content_top + 14, titles_text(rows_.size()), t.faint);
        const Rect body{0, m.content_top + 90, c.width(), m.footer_top - 56 - (m.content_top + 90)};
        if (rows_.empty()) {
            if (loading_) draw_loading(c, m, body, "");
            return;
        }
        int y = m.downloads_top;
        for (int i = nav_.top; i < std::min((int)rows_.size(), nav_.top + visible); ++i) {
            const Title& r = rows_[i];
            const bool on = i == nav_.index;
            const Rect row{m.margin_x, y, m.content_w - 30, row_h - 16};
            ctx.app.add_target(row, i);
            const int bh = row.h - 20, bw = bh;
            if (style().classic) {
                c.fill_rounded(row, 16, on ? t.surface_hi : gfx::with_alpha(t.surface, 200));
                if (on) c.stroke_rounded({row.x - 4, row.y - 4, row.w + 8, row.h + 8}, 19, 3, t.focus);
            } else {
                c.fill_rounded(row, 12, on ? t.surface_hi : gfx::with_alpha(t.surface, 200));
                if (on) draw_focus_ring(c, row, 12);
            }
            draw_cover(c, {row.x + 20, row.y + 10, bw, bh}, r.icon, r.name, 0, 0, true);
            const int tx = row.x + 24 + bw + 32, text_w = row.w - (tx - row.x) - 40;
            const int idw = gfx::text_width(Face::Sans, m.small_px, r.id);
            draw_ticker(c, Face::SansBold, 30, tx, row.y + 20, text_w - idw - 30, r.name, t.text, on);
            gfx::draw_text(c, Face::Sans, m.small_px, tx + text_w - idw, row.y + 28, r.id, t.faint);
            std::string state = r.version.empty() ? std::string() : "v" + r.version;
            const auto size = g_sizes.find(r.id);
            const std::string bytes = size != g_sizes.end() ? lib::format_bytes(size->second) : std::string("\xE2\x80\xA6");
            state += (state.empty() ? "" : "  \xC2\xB7  ") + bytes;
            gfx::draw_text(c, Face::SansSemiBold, m.small_px, tx, row.y + 68,
                           gfx::ellipsize(Face::SansSemiBold, m.small_px, state, text_w), t.muted);
            y += row_h;
        }
        draw_scrollbar(c, {m.right + 6, m.downloads_top, 6, visible * row_h - 16}, nav_.top, visible, (int)rows_.size());
    }

private:
    static Item item_of(const Title& t) {
        Item item;
        item.title_id = t.id;
        item.name = t.name;
        return item;
    }

    void load() {
        if (loading_) return;
        loading_ = true;
        generation_ = store::installed_generation();
        const std::string root = ctx.content.system_root();
        content::Backend* backend = &ctx.content;
        lib::async<std::vector<Title>>(
            token_, [root, backend] { return read_titles(root, backend->scan_installed().apps); },
            [this](std::vector<Title>& found) {
                loading_ = false;
                const std::string was = rows_.empty() ? std::string() : rows_[nav_.index].id;
                rows_ = std::move(found);
                for (int i = 0; i < (int)rows_.size(); ++i)
                    if (rows_[i].id == was) nav_.index = i;
                nav_.clamp((int)rows_.size(), ctx.metrics.download_rows);
                if (g_sizes_generation != generation_) {
                    g_sizes.clear();
                    g_sizes_generation = generation_;
                }
                size_next();
                lib::request_redraw();
            },
            0);
    }

    void size_next() {
        if (sizing_) return;
        for (const Title& r : rows_) {
            if (g_sizes.count(r.id)) continue;
            sizing_ = true;
            const std::string id = r.id, dir = r.dir;
            const lib::CancelToken stop = token_;
            lib::async<uint64_t>(
                token_, [dir, stop] { return folder_size(dir, stop); },
                [this, id](uint64_t& bytes) {
                    g_sizes[id] = bytes;
                    sizing_ = false;
                    size_next();
                    lib::request_redraw();
                },
                0);
            return;
        }
    }

    int tab_;
    std::vector<Title> rows_;
    ListNav nav_;
    bool loading_ = false, sizing_ = false;
    uint32_t generation_ = 0;
};

namespace detail {
std::unique_ptr<Screen> make_installed_screen(const Context& ctx, int tab) {
    return std::make_unique<InstalledScreen>(ctx, tab);
}
}

}
