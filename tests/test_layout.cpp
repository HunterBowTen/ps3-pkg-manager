#include <stdio.h>
#include <unistd.h>

#include <string>
#include <vector>

#include "content/api/backend.h"
#include "core/fs.h"
#include "core/worker.h"
#include "gfx/canvas.h"
#include "gfx/font.h"
#include "pal/services.h"
#include "platform/services.h"
#include "store/catalog.h"
#include "store/store.h"
#include "test.h"
#include "ui/app.h"
#include "ui/theme.h"

namespace {

class LayoutStorage final : public pal::Storage {
public:
    LayoutStorage(pal::Storage& real, std::string root) : real_(real), root_(std::move(root)) {}
    std::string data_root() override { return root_; }
    std::string assets_root() override { return real_.assets_root(); }
    std::vector<std::string> removable_roots() override { return {}; }

private:
    pal::Storage& real_;
    std::string root_;
};

struct RestoreServices {
    ui::ThemeId theme = ui::theme_id();
    ~RestoreServices() {
        ui::set_theme(theme);
        pal::install(platform::services());
    }
};

ui::Input press(uint32_t button) {
    ui::Input in;
    in.held = in.pressed = in.repeated = in.digital = button;
    return in;
}

void tap(ui::App& app, uint32_t button) {
    app.handle(press(button));
    app.handle(ui::Input());
}

bool inside(const gfx::Rect& r, const gfx::Rect& area) {
    return r.x >= area.x && r.y >= area.y && r.right() <= area.right() && r.bottom() <= area.bottom();
}

std::string text_of(const gfx::Rect& r) {
    char s[64];
    snprintf(s, sizeof s, "%d,%d %dx%d", r.x, r.y, r.w, r.h);
    return s;
}

int check_frame(ui::App& app, const std::string& what) {
    const ui::Metrics& m = app.metrics();
    gfx::DrawList list;
    {
        gfx::Canvas c(list, nullptr, m.w + 512, m.h, m.w, m.h);
        app.render(c);
    }
    int glyphs = 0, outside = 0, in_header = 0, in_footer = 0;
    for (const gfx::Quad& q : list.quads()) {
        if (q.op != gfx::Op::Glyph) continue;
        const gfx::Rect shown = q.r.intersect(list.clips()[q.clip]);
        if (shown.empty()) continue;
        ++glyphs;
        if (shown.bottom() <= m.header_h) ++in_header;
        if (shown.y >= m.footer_top) ++in_footer;
        if (!inside(shown, m.safe)) {
            if (outside++ < 3)
                printf("    %s: text at %s outside the safe area %s\n", what.c_str(), text_of(shown).c_str(),
                       text_of(m.safe).c_str());
        }
    }
    CHECK(glyphs > 0);
    if (!(in_header > 0 && in_footer > 0)) printf("    %s: header text %d, footer text %d\n", what.c_str(), in_header, in_footer);
    CHECK(in_header > 0 && in_footer > 0);
    CHECK(outside == 0);
    const auto& targets = app.targets();
    int overlaps = 0;
    for (size_t i = 0; i < targets.size(); ++i) {
        CHECK(inside(targets[i].r, {0, 0, m.w, m.h}));
        for (size_t j = i + 1; j < targets.size(); ++j) {
            if (targets[i].layer != targets[j].layer) continue;
            if (targets[i].r.intersect(targets[j].r).empty()) continue;
            if (overlaps++ < 3)
                printf("    %s: targets %s and %s overlap\n", what.c_str(), text_of(targets[i].r).c_str(),
                       text_of(targets[j].r).c_str());
        }
    }
    CHECK(overlaps == 0);
    return (int)targets.size();
}

int tab_index(const ui::App& app, const std::string& name) {
    const auto tabs = ui::tab_names(app.context());
    for (int i = 0; i < (int)tabs.size(); ++i)
        if (tabs[i] == name) return i;
    return -1;
}

template <typename Done>
void settle(ui::App& app, Done done) {
    for (int i = 0; i < 200 && !done(); ++i) {
        lib::run_completions();
        app.handle(ui::Input());
        usleep(5000);
    }
}

void check_screens(ui::App& app, store::Store& store, const char* profile_name, const char* theme_name) {
    const std::string where = std::string(profile_name) + "/" + theme_name + " ";
    app.open();
    CHECK(app.top() && ui::screen_name(*app.top()) == "StoreScreen");
    CHECK(check_frame(app, where + "grid") > 4);
    tap(app, pal::buttons::kDown);
    CHECK(check_frame(app, where + "grid, second row") > 4);

    tap(app, pal::buttons::kCross);
    CHECK(app.top() && ui::screen_name(*app.top()) == "DetailsScreen");
    CHECK(check_frame(app, where + "details") >= 2);
    tap(app, pal::buttons::kCircle);

    tap(app, pal::buttons::kTriangle);
    CHECK(app.top() && ui::screen_name(*app.top()) == "MenuScreen");
    CHECK(check_frame(app, where + "sort & filter") > 3);
    tap(app, pal::buttons::kCircle);

    tap(app, pal::buttons::kSquare);
    CHECK(app.top() && ui::screen_name(*app.top()) == "KeyboardScreen");
    CHECK(check_frame(app, where + "search keyboard") > 40);
    tap(app, pal::buttons::kCircle);

    const int downloads = tab_index(app, "Downloads");
    CHECK(downloads >= 0);
    app.switch_tab(downloads);
    app.handle(ui::Input());
    const int tabs = (int)ui::tab_names(app.context()).size();
    int rows = 0;
    settle(app, [&] { return (rows = check_frame(app, where + "downloads")) > tabs; });
    CHECK(rows > tabs + 1);

    const int settings = tab_index(app, "Settings");
    CHECK(settings >= 0);
    app.switch_tab(settings);
    app.handle(ui::Input());
    CHECK(check_frame(app, where + "settings") > 3);
    for (int i = 0; i < 12; ++i) {
        tap(app, pal::buttons::kDown);
        check_frame(app, where + "settings, sections");
    }
    tap(app, pal::buttons::kCross);
    for (int i = 0; i < 12; ++i) {
        tap(app, pal::buttons::kDown);
        check_frame(app, where + "settings, rows");
    }
    CHECK(check_frame(app, where + "settings, bottom") > 3);
    tap(app, pal::buttons::kUp);
    tap(app, pal::buttons::kUp);
    tap(app, pal::buttons::kCross);
    CHECK(app.top() && ui::screen_name(*app.top()) == "AboutScreen");
    check_frame(app, where + "about");
    tap(app, pal::buttons::kCircle);
    app.close_all();
    (void)store;
}

}

TEST(layout_profiles_keep_text_safe_and_rows_apart) {
    if (!gfx::fonts_init("third_party/fonts")) {
        printf("    no fonts in third_party/fonts: skipped\n");
        return;
    }
    const std::string data = lib::join_path(test::temp_dir(), "layout-data");
    lib::make_dirs(lib::join_path(data, "ContentJSONs"));
    std::string list;
    for (int i = 0; i < 30; ++i) {
        char id[8];
        snprintf(id, sizeof id, "%05d", i);
        const std::string content_id = std::string("UP0001-NPUB9") + (id + 1) + "_00-00000000000" + id;
        const std::string name = i % 3 ? std::string("Layout Game ") + id
                                       : std::string("A Rather Long Title Name For Layout Game ") + id + " (US)";
        list += content_id + ";0;" + name + ";A test entry.;0123456789ABCDEF0123456789ABCDEF;" +
                "http://127.0.0.1:9/pkg/" + content_id + ".pkg;" + std::to_string(100000000 + i) + ";\n";
    }
    CHECK(lib::write_file_atomic(lib::join_path(data, "ContentJSONs/pkgi_games.txt"), list));

    RestoreServices restore;
    pal::Services services = platform::services();
    LayoutStorage storage(*services.storage, data);
    services.storage = &storage;
    pal::install(services);

    content::Backend& backend = content::platform_backend();
    store::Store store(services, backend);
    auto catalog = std::make_shared<store::Catalog>();
    catalog->load();
    CHECK(catalog->loaded() && catalog->items(store::Category::Games).size() == 30);
    store.set_catalog(catalog);

    const std::string folder = catalog->config().download_path;
    lib::make_dirs(folder);
    for (const char* name : {"[NPUB90001] One.pkg.part", "[NPUB90002] Two with a much longer name than fits.pkg",
                             "[NPUB90003] Three.pkg.part", "[NPUB90004] Four.pkg", "[NPUB90005] Five.pkg.part",
                             "[NPUB90006] Six.pkg"})
        CHECK(lib::write_file_atomic(lib::join_path(folder, name), std::string(4096, '\0')));

    lib::workers_start(2);
    {
        ui::App app(services, backend, store);
        const pal::Layout layouts[] = {pal::Layout::Tv, pal::Layout::Compact};
        const ui::ThemeId themes[] = {ui::ThemeId::Obsidian, ui::ThemeId::Ps3};
        for (pal::Layout layout : layouts) {
            pal::ScreenKind screen;
            screen.layout = layout;
            app.set_profile(ui::profile_for(screen));
            const ui::Metrics& m = app.metrics();
            CHECK(m.w == pal::layout_width(layout) && m.h == pal::layout_height(layout));
            CHECK(inside(m.safe, {0, 0, m.w, m.h}));
            for (ui::ThemeId theme : themes) {
                ui::set_theme(theme);
                check_screens(app, store, layout == pal::Layout::Tv ? "tv" : "compact", ui::theme_name(theme));
            }
        }
    }
    lib::workers_stop();
}

TEST(layout_metrics_tv_and_compact) {
    pal::ScreenKind tv_screen;
    const ui::Metrics tv = ui::make_metrics(ui::profile_for(tv_screen));
    CHECK(tv.w == 1920 && tv.h == 1080);
    CHECK(tv.edge_x == 96 && tv.right == 1824 && tv.right - tv.edge_x == 1728);
    CHECK(tv.margin_x == 232 && tv.content_w == 1592 && tv.rail_cx - tv.rail_w / 2 >= tv.safe.x);
    CHECK(tv.header_h == 132 && tv.content_top == 150 && tv.footer_top == 996 && tv.grid_y == 214);
    CHECK(tv.download_rows == 5);
    CHECK(tv.kb(1240) == 1240 && tv.grid_columns(5) == 5);
    const ui::GridFit fit = ui::fit_grid(tv.right - tv.edge_x, 5);
    CHECK(fit.box_w == 304 && fit.col_pitch == 356 && fit.row_pitch == 396);
    const ui::GridFit beside_rail = ui::fit_grid(tv.content_w, 5);
    CHECK(beside_rail.box_w == 276 && beside_rail.row_pitch == 368);

    pal::ScreenKind compact_screen;
    compact_screen.layout = pal::Layout::Compact;
    const ui::Metrics compact = ui::make_metrics(ui::profile_for(compact_screen));
    CHECK(compact.w == 1280 && compact.h == 720);
    CHECK(compact.grid_columns(5) == 4 && compact.grid_columns(4) == 3 && compact.grid_columns(7) == 6);
    CHECK(compact.download_rows >= 3);
    CHECK(compact.footer_cy + 20 < compact.safe.bottom());
}
