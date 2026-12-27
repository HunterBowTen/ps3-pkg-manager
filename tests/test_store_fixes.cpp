#include <string>

#include "content/api/backend.h"
#include "core/fs.h"
#include "pal/services.h"
#include "platform/services.h"
#include "store/store.h"
#include "test.h"
#include "ui/app.h"
#include "ui/screens.h"
#include "ui/screens/common.h"

namespace {

class FixesStorage final : public pal::Storage {
public:
    FixesStorage(pal::Storage& real, std::string root) : real_(real), root_(std::move(root)) {}
    std::string data_root() override { return root_; }
    std::string assets_root() override { return real_.assets_root(); }
    std::vector<std::string> removable_roots() override { return {}; }

private:
    pal::Storage& real_;
    std::string root_;
};

struct RestoreFixesServices {
    ~RestoreFixesServices() { pal::install(platform::services()); }
};

ui::Input hold(uint32_t button, bool pressed) {
    ui::Input in;
    in.held = in.repeated = in.digital = button;
    if (pressed) in.pressed = button;
    return in;
}

std::string games_list(const std::vector<int>& numbers) {
    std::string list;
    for (int i : numbers) {
        const std::string n = "0000" + std::to_string(i);
        const std::string content_id = "UP0001-NPUB9" + n.substr(1) + "_00-000000000000000" + std::to_string(i);
        list += content_id + ";0;Synthetic Game " + n + ";A test entry.;0123456789ABCDEF0123456789ABCDEF;" +
                "http://127.0.0.1:9/pkg/" + content_id + ".pkg;" + std::to_string(100000000 + i) + ";\n";
    }
    return list;
}

std::shared_ptr<store::Catalog> load_games(const std::string& data, const std::vector<int>& numbers) {
    lib::make_dirs(lib::join_path(data, "ContentJSONs"));
    lib::write_file_atomic(lib::join_path(data, "ContentJSONs/pkgi_games.txt"), games_list(numbers));
    auto catalog = std::make_shared<store::Catalog>();
    catalog->load();
    return catalog;
}

}

TEST(catalogs_get_their_own_generation) {
    store::Catalog a, b;
    CHECK(a.generation() != 0 && b.generation() != 0);
    CHECK(b.generation() > a.generation());
}

TEST(store_grid_rebuilds_after_the_catalog_shrinks_under_it) {
    using namespace pal::buttons;
    const std::string data = lib::join_path(test::temp_dir(), "fixes-shrink");
    RestoreFixesServices restore;
    pal::Services services = platform::services();
    FixesStorage storage(*services.storage, data);
    services.storage = &storage;
    pal::install(services);

    content::Backend& backend = content::platform_backend();
    store::Store store(services, backend);
    auto catalog = load_games(data, {0, 1, 2, 3, 4, 5, 6, 7});
    CHECK(catalog->loaded() && catalog->items(store::Category::Games).size() == 8);
    store.set_catalog(catalog);

    ui::App app(services, backend, store);
    app.open();
    app.handle(hold(kDown, true));
    app.handle(ui::Input());
    ui::Screen* top = app.top();
    CHECK(top && ui::screen_name(*top) == "StoreScreen" && top->subject() == "Synthetic Game 00005");

    auto smaller = load_games(data, {0, 1, 5});
    CHECK(smaller->loaded() && smaller->items(store::Category::Games).size() == 3);
    store.set_catalog(smaller);
    CHECK(top->subject().empty());
    CHECK(top->footer_note().warn == false);
    top->hints();
    app.handle(ui::Input());
    top = app.top();
    CHECK(top && top->subject() == "Synthetic Game 00005");

    auto smallest = load_games(data, {0});
    store.set_catalog(smallest);
    app.handle(ui::Input());
    top = app.top();
    CHECK(top && top->subject() == "Synthetic Game 00000");
    app.close_all();
}

TEST(settings_right_that_enters_a_section_does_not_change_the_language) {
    using namespace pal::buttons;
    const std::string data = lib::join_path(test::temp_dir(), "fixes-settings");
    RestoreFixesServices restore;
    pal::Services services = platform::services();
    FixesStorage storage(*services.storage, data);
    services.storage = &storage;
    pal::install(services);

    content::Backend& backend = content::platform_backend();
    store::Store store(services, backend);
    auto catalog = load_games(data, {0, 1});
    store.set_catalog(catalog);
    ui::App app(services, backend, store);
    app.open();
    const auto names = ui::tab_names(app.context());
    int settings = -1;
    for (int i = 0; i < (int)names.size(); ++i)
        if (names[i] == "Settings") settings = i;
    CHECK(settings > 0);
    app.switch_tab(settings);
    app.handle(ui::Input());
    ui::Screen* top = app.top();
    CHECK(top && ui::screen_name(*top) == "SettingsScreen");

    for (int i = 0; i < 8; ++i) {
        app.handle(hold(kUp, true));
        app.handle(ui::Input());
    }
    app.handle(hold(kCross, true));
    app.handle(ui::Input());
    for (int i = 0; i < 12; ++i) {
        app.handle(hold(kUp, true));
        app.handle(ui::Input());
    }
    app.handle(hold(kCircle, true));
    app.handle(ui::Input());

    const std::string original = store.catalog()->config().language;
    app.handle(hold(kRight, true));
    for (int i = 0; i < 5; ++i) app.handle(hold(kRight, false));
    CHECK(store.catalog()->config().language == original);
    app.handle(ui::Input());
    app.handle(hold(kRight, true));
    const std::string changed = store.catalog()->config().language;
    CHECK(changed != original);

    store.catalog()->config().language = original;
    ui::apply_appearance(app.context(), store.catalog()->config());
    app.close_all();
}

TEST(search_finds_an_imported_classic_grouped_with_another_version) {
    const std::string data = lib::join_path(test::temp_dir(), "classic-search");
    RestoreFixesServices restore;
    pal::Services services = platform::services();
    FixesStorage storage(*services.storage, data);
    services.storage = &storage;
    pal::install(services);
    const auto lists = lib::join_path(data, "ContentJSONs");
    lib::make_dirs(lists);
    CHECK(lib::write_file_atomic(lib::join_path(lists, "pkgi_games.txt"),
                                 "contentid\ttype\tname\tdescription\trap\turl\tsize\tchecksum\n"
                                 "UP0000-NPUD20001_00-0000000000000001\t1\tExample\t\t\thttp://example.org/a\t100\t\n"
                                 "UP0000-SLUS20152_00-PS2CLASSICS00000\t1\tExample (Vault)\t\t\thttp://example.org/b\t50\t\n"));
    auto catalog = std::make_shared<store::Catalog>();
    catalog->load();
    const auto& items = catalog->items(store::Category::PS2);
    CHECK(items.size() == 2 && items[1].other_version);
    auto& backend = content::platform_backend();
    store::Store store(services, backend);
    store.set_catalog(catalog);
    ui::App app(services, backend, store);
    ui::detail::g_search = "vault";
    app.open();
    app.handle(ui::Input());
    CHECK(app.top() && app.top()->subject() == "Example (Vault)");
    ui::detail::g_search.clear();
}
