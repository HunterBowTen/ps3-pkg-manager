#include <stdio.h>

#include <string>
#include <vector>

#include "content/api/backend.h"
#include "core/fs.h"
#include "gfx/canvas.h"
#include "gfx/font.h"
#include "pal/services.h"
#include "platform/sdl/letterbox.h"
#include "platform/services.h"
#include "store/catalog.h"
#include "store/store.h"
#include "test.h"
#include "ui/app.h"
#include "ui/i18n.h"
#include "ui/theme.h"

namespace {

using Kind = pal::PointerEvent::Kind;
using Target = ui::App::Target;

class PointerStorage final : public pal::Storage {
public:
    PointerStorage(pal::Storage& real, std::string root) : real_(real), root_(std::move(root)) {}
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

void draw(ui::App& app) {
    const ui::Metrics& m = app.metrics();
    gfx::DrawList list;
    gfx::Canvas c(list, nullptr, m.w, m.h, m.w, m.h);
    app.render(c);
}

void send(ui::App& app, Kind kind, int x, int y, bool secondary = false, bool touch = false, int wheel = 0) {
    pal::PointerEvent e;
    e.kind = kind;
    e.x = x;
    e.y = y;
    e.secondary = secondary;
    e.touch = touch;
    e.wheel = wheel;
    app.pointer(e);
}
void click(ui::App& app, int x, int y, bool right = false) {
    send(app, Kind::Down, x, y, right);
    send(app, Kind::Up, x, y, right);
}

const Target* find(const ui::App& app, int layer, int id) {
    for (const Target& t : app.targets())
        if (t.layer == layer && t.id == id) return &t;
    return nullptr;
}
int cx(const Target& t) { return t.r.x + t.r.w / 2; }
int cy(const Target& t) { return t.r.y + t.r.h / 2; }

std::string top_name(ui::App& app) { return app.top() ? ui::screen_name(*app.top()) : ""; }
std::string subject(ui::App& app) { return app.top() ? app.top()->subject() : ""; }
std::string game(int i) {
    char s[32];
    snprintf(s, sizeof s, "Pointer Game %05d", i);
    return s;
}

int tab_index(const ui::App& app, const std::string& name) {
    const auto tabs = ui::tab_names(app.context());
    for (int i = 0; i < (int)tabs.size(); ++i)
        if (tabs[i] == name) return i;
    return -1;
}

void check_pointer(ui::App& app, store::Store& store) {
    const int cols = app.metrics().grid_columns(store.catalog()->config().grid_columns);

    app.open();
    draw(app);
    CHECK(top_name(app) == "StoreScreen" && subject(app) == game(0));
    const Target* tile = find(app, 0, 2);
    CHECK(tile && !tile->partial);
    if (!tile) return;
    const Target* cut = find(app, 0, cols * 2);
    if (cut && cut->partial) {
        send(app, Kind::Move, cx(*cut), cut->r.y + cut->r.h / 2);
        CHECK(subject(app) == game(0));
    }
    send(app, Kind::Move, cx(*tile), cy(*tile));
    CHECK(subject(app) == game(2));
    tap(app, pal::buttons::kCross);
    CHECK(top_name(app) == "DetailsScreen" && subject(app) == game(2));

    draw(app);
    click(app, 10, 10, true);
    CHECK(top_name(app) == "StoreScreen");

    draw(app);
    tile = find(app, 0, 3);
    CHECK(tile != nullptr);
    if (!tile) return;
    click(app, cx(*tile), cy(*tile));
    CHECK(top_name(app) == "DetailsScreen" && subject(app) == game(3));
    click(app, cx(*tile), cy(*tile));
    CHECK(top_name(app) == "DetailsScreen");
    draw(app);
    CHECK(find(app, 1, 0) != nullptr);
    tap(app, pal::buttons::kCircle);
    CHECK(top_name(app) == "StoreScreen");

    app.open();
    draw(app);
    const ui::Metrics& m = app.metrics();
    click(app, 4, 4);
    click(app, m.margin_x + 4, m.footer_cy);
    send(app, Kind::Move, 4, m.h - 4);
    CHECK(top_name(app) == "StoreScreen" && subject(app) == game(0));
    const Target* a = find(app, 0, 1);
    const Target* b = find(app, 0, 2);
    CHECK(a && b);
    if (a && b) {
        send(app, Kind::Down, cx(*a), cy(*a));
        send(app, Kind::Up, cx(*b), cy(*b));
        CHECK(top_name(app) == "StoreScreen");
    }

    draw(app);
    send(app, Kind::Wheel, m.w / 2, m.h / 2, false, false, 2);
    CHECK(subject(app) == game(2 * cols));
    send(app, Kind::Wheel, m.w / 2, m.h / 2, false, false, -1);
    CHECK(subject(app) == game(cols));

    draw(app);
    const Target* search = find(app, ui::App::kFooterLayer, (int)pal::buttons::kSquare);
    CHECK(search != nullptr);
    if (search) click(app, cx(*search), cy(*search));
    CHECK(top_name(app) == "KeyboardScreen");
    draw(app);
    CHECK(find(app, 1, 16 + 9) != nullptr);
    if (const Target* key = find(app, 1, 16 + 9)) send(app, Kind::Move, cx(*key), cy(*key));
    click(app, 4, m.h / 2);
    CHECK(top_name(app) == "KeyboardScreen");
    click(app, 4, 4, true);
    CHECK(top_name(app) == "StoreScreen");

    draw(app);
    const int downloads = tab_index(app, "Downloads"), settings = tab_index(app, "Settings");
    CHECK(downloads > 0 && settings > 0);
    const Target* tab = find(app, ui::App::kHeaderLayer, downloads);
    CHECK(tab != nullptr);
    if (tab) click(app, cx(*tab), cy(*tab));
    CHECK(top_name(app) == "DownloadsScreen" && app.top()->tab() == downloads);
    draw(app);
    tab = find(app, ui::App::kHeaderLayer, settings);
    if (tab) click(app, cx(*tab), cy(*tab));
    CHECK(top_name(app) == "SettingsScreen");

    draw(app);
    for (const Target& t : app.targets()) {
        if (t.layer != 0 || t.id < 1000) continue;
        send(app, Kind::Move, cx(t), cy(t));
        if (subject(app) == "Appearance") {
            click(app, cx(t), cy(t));
            break;
        }
    }
    CHECK(subject(app) != "Appearance");
    auto& cfg = store.catalog()->config();
    const Target* grid_row = nullptr;
    for (int scrolled = 0; scrolled < 20 && !grid_row; ++scrolled) {
        draw(app);
        for (const Target& t : app.targets()) {
            if (t.layer != 0 || t.partial || t.id >= 1000) continue;
            send(app, Kind::Move, cx(t), cy(t));
            if (subject(app) == "Grid size") {
                grid_row = &t;
                break;
            }
        }
        if (!grid_row) send(app, Kind::Wheel, m.w / 2, m.h / 2, false, false, 3);
    }
    CHECK(grid_row != nullptr);
    if (grid_row) {
        const gfx::Rect r = grid_row->r;
        const int before = cfg.grid_columns;
        click(app, r.right() - 34, cy(*grid_row));
        CHECK(cfg.grid_columns == std::min(ui::kMaxColumns, before + 1));
        CHECK(subject(app) == "Grid size");
        const std::string value = "\xE2\x80\xB9  " + ui::Tf("{1} a row", {std::to_string(m.grid_columns(cfg.grid_columns))}) +
                                  "  \xE2\x80\xBA";
        const int vw = gfx::text_width(gfx::Face::SansSemiBold, m.body_px, value);
        draw(app);
        click(app, r.right() - 30 - vw + 6, r.y + r.h / 2);
        CHECK(cfg.grid_columns == before);
        CHECK(top_name(app) == "SettingsScreen");
    }

    app.open();
    draw(app);
    tile = find(app, 0, cols + 1);
    CHECK(tile != nullptr);
    if (!tile) return;
    send(app, Kind::Move, cx(*tile), cy(*tile), false, true);
    CHECK(subject(app) == game(0));
    send(app, Kind::Down, cx(*tile), cy(*tile), false, true);
    send(app, Kind::Up, cx(*tile), cy(*tile), false, true);
    CHECK(top_name(app) == "DetailsScreen" && subject(app) == game(cols + 1));
    draw(app);
    send(app, Kind::Down, 300, 300, true, true);
    send(app, Kind::Up, 300, 300, true, true);
    CHECK(top_name(app) == "StoreScreen");

    app.open();
    draw(app);
    tile = find(app, 0, 0);
    CHECK(tile != nullptr);
    if (!tile) return;
    const int x0 = cx(*tile), y0 = cy(*tile), pitch = tile->r.h;
    send(app, Kind::Down, x0, y0, false, true);
    for (int i = 1; i <= 10; ++i) send(app, Kind::Move, x0, y0 - (2 * pitch + 40) * i / 10, false, true);
    send(app, Kind::Up, x0, y0 - 2 * pitch - 40, false, true);
    CHECK(top_name(app) == "StoreScreen" && subject(app) == game(2 * cols));
    draw(app);
    send(app, Kind::Down, x0, y0, false, true);
    send(app, Kind::Cancel, x0, y0, false, true);
    send(app, Kind::Up, x0, y0, false, true);
    CHECK(top_name(app) == "StoreScreen");
    app.close_all();
}

}

TEST(pointer_hover_click_wheel_tabs_and_touch) {
    if (!gfx::fonts_init("third_party/fonts")) {
        printf("    no fonts in third_party/fonts: skipped\n");
        return;
    }
    const std::string data = lib::join_path(test::temp_dir(), "pointer-data");
    lib::make_dirs(lib::join_path(data, "ContentJSONs"));
    std::string list;
    for (int i = 0; i < 40; ++i) {
        char id[8];
        snprintf(id, sizeof id, "%05d", i);
        const std::string content_id = std::string("UP0001-NPUB9") + (id + 1) + "_00-00000000000" + id;
        list += content_id + ";0;" + game(i) + ";A test entry.;0123456789ABCDEF0123456789ABCDEF;" +
                "http://127.0.0.1:9/pkg/" + content_id + ".pkg;" + std::to_string(100000000 + i) + ";\n";
    }
    CHECK(lib::write_file_atomic(lib::join_path(data, "ContentJSONs/pkgi_games.txt"), list));
    CHECK(lib::write_file_atomic(lib::join_path(data, "config.json"),
                                 "{\"FILTERING\":{\"SORT\":{\"type\":\"name\",\"ascending\":true},"
                                 "\"REGIONS\":[\"USA\",\"Europe\",\"Japan\",\"Asia\"]},"
                                 "\"PKGMANAGER\":{\"sortChosen\":true,\"regionsChosen\":true}}"));

    RestoreServices restore;
    pal::Services services = platform::services();
    PointerStorage storage(*services.storage, data);
    services.storage = &storage;
    pal::install(services);

    content::Backend& backend = content::platform_backend();
    store::Store store(services, backend);
    auto catalog = std::make_shared<store::Catalog>();
    catalog->load();
    CHECK(catalog->loaded() && catalog->items(store::Category::Games).size() == 40);
    store.set_catalog(catalog);

    ui::set_theme(ui::ThemeId::Obsidian);
    ui::App app(services, backend, store);
    for (pal::Layout layout : {pal::Layout::Tv, pal::Layout::Compact}) {
        pal::ScreenKind screen;
        screen.layout = layout;
        screen.pointer = true;
        app.set_profile(ui::profile_for(screen));
        check_pointer(app, store);
    }
}

TEST(pointer_none_on_a_console) {
    class Pad final : public pal::Input {
    public:
        pal::Pad read() override { return pal::Pad(); }
        const pal::ButtonLabels& labels() override { return labels_; }

    private:
        pal::ButtonLabels labels_;
    } pad;
    pal::PointerEvent e;
    CHECK(!pad.next_pointer(e));
    const ui::Profile tv = ui::profile_for(pal::ScreenKind());
    CHECK(!tv.pointer && !tv.touch);
}

TEST(pointer_window_to_logical_letterbox) {
    using platform::sdl::letterbox;
    using platform::sdl::window_to_logical;
    const platform::sdl::Box same = letterbox(1600, 900, 1920, 1080);
    CHECK(same.x == 0 && same.y == 0 && same.w == 1600 && same.h == 900);
    const platform::sdl::Box tall = letterbox(1000, 700, 1920, 1080);
    CHECK(tall.x == 0 && tall.w == 1000 && tall.h == 562 && tall.y == 69);
    const platform::sdl::Box wide = letterbox(2000, 900, 1920, 1080);
    CHECK(wide.y == 0 && wide.h == 900 && wide.w == 1600 && wide.x == 200);

    int x = 0, y = 0;
    window_to_logical(800, 450, 1600, 900, 3200, 1800, 1920, 1080, 1920, 1080, x, y);
    CHECK(x == 960 && y == 540);
    window_to_logical(0, 0, 1600, 900, 3200, 1800, 1920, 1080, 1920, 1080, x, y);
    CHECK(x == 0 && y == 0);
    window_to_logical(500, 69, 1000, 700, 1000, 700, 1920, 1080, 1920, 1080, x, y);
    CHECK(x == 960 && y == 0);
    window_to_logical(500, 10, 1000, 700, 1000, 700, 1920, 1080, 1920, 1080, x, y);
    CHECK(y < 0);
    window_to_logical(999, 630, 1000, 700, 1000, 700, 1920, 1080, 1920, 1080, x, y);
    CHECK(x == 1918 && y == 1078);
    window_to_logical(200, 450, 2000, 900, 2000, 900, 1920, 1080, 1920, 1080, x, y);
    CHECK(x == 0 && y == 540);
    window_to_logical(100, 450, 2000, 900, 2000, 900, 1920, 1080, 1920, 1080, x, y);
    CHECK(x < 0);
    window_to_logical(427, 240, 854, 480, 854, 480, 853, 480, 1280, 720, x, y);
    CHECK(x == 640 && y == 360);
}
