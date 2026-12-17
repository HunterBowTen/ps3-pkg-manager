#include <stdio.h>

#include <string>

#include "content/ps3/rules_ps3.h"
#include "core/fs.h"
#include "pal/services.h"
#include "platform/services.h"
#include "store/catalog.h"
#include "test.h"

namespace {

class DataIn final : public pal::Storage {
public:
    DataIn(pal::Storage& real, std::string root) : real_(real), root_(std::move(root)) {}
    std::string data_root() override { return root_; }
    std::string assets_root() override { return real_.assets_root(); }
    std::vector<std::string> removable_roots() override { return {}; }

private:
    pal::Storage& real_;
    std::string root_;
};

struct RestoreServices {
    ~RestoreServices() { pal::install(platform::services()); }
};

store::Config config_in(const std::string& data) {
    RestoreServices restore;
    pal::Services services = platform::services();
    DataIn storage(*services.storage, data);
    services.storage = &storage;
    pal::install(services);
    store::Catalog catalog;
    catalog.load();
    return catalog.config();
}

std::string settings_in(const std::string& data) {
    const store::Config c = config_in(data);
    std::string regions;
    for (const auto& r : c.regions) regions += r + ",";
    return "sort=" + c.sort + " asc=" + std::to_string(c.ascending) + " regions=" + regions +
           " theme=" + c.theme + " music=" + c.music + " vol=" + std::to_string(c.music_volume) +
           " fx=" + std::to_string(c.sound_effects) + " cols=" + std::to_string(c.grid_columns) +
           " bg=" + c.background + " lang=" + c.language + " installed=" + std::to_string((int)c.installed_filter) +
           " chips=" + std::to_string(c.score_chips) + " debug=" + std::to_string(c.debug_log);
}

}

TEST(first_launch_matches_the_launches_after_it) {
    const std::string none = lib::join_path(test::temp_dir(), "first-launch-none");
    const std::string empty = lib::join_path(test::temp_dir(), "first-launch-empty");
    const std::string broken = lib::join_path(test::temp_dir(), "first-launch-broken");
    lib::make_dirs(none);
    lib::make_dirs(empty);
    lib::make_dirs(broken);
    lib::write_file_atomic(lib::join_path(empty, "config.json"), "{}");
    lib::write_file_atomic(lib::join_path(broken, "config.json"), "{ not json");
    const std::string first = settings_in(none), from_empty = settings_in(empty), from_broken = settings_in(broken);
    if (first != from_empty || first != from_broken)
        printf("  no file: %s\n  {}:      %s\n  broken:  %s\n", first.c_str(), from_empty.c_str(), from_broken.c_str());
    CHECK(first == from_empty);
    CHECK(first == from_broken);
    CHECK(first.find("sort=popularity asc=0 ") != std::string::npos);
    CHECK(first.find(" regions=USA,") != std::string::npos || first.find(" regions=Europe,") != std::string::npos ||
          first.find(" regions=Japan,") != std::string::npos || first.find(" regions=Asia,") != std::string::npos);
    CHECK(first.find(" music=off vol=30 ") != std::string::npos);
    CHECK(first.find(" theme=ps3 ") != std::string::npos);
    CHECK(store::Config().theme == "ps3");
}

TEST(removed_themes_load_as_wave_blue) {
    for (const char* old : {"modern", "arcade", "purple"}) {
        const std::string data = lib::join_path(test::temp_dir(), std::string("removed-theme-") + old);
        lib::make_dirs(data);
        lib::write_file_atomic(lib::join_path(data, "config.json"),
                               std::string("{\"PKGMANAGER\":{\"themeChosen\":true,\"theme\":\"") + old +
                                   "\",\"palettes\":{\"ps3\":2,\"modern\":1,\"ember\":2}}}");
        const store::Config c = config_in(data);
        CHECK(c.theme == "ps3");
        CHECK(c.palettes.count("ps3") == 0 && c.palettes.count("modern") == 0);
        CHECK(c.palettes.count("ember") == 1);
    }
    const std::string kept = lib::join_path(test::temp_dir(), "kept-theme-ps3");
    lib::make_dirs(kept);
    lib::write_file_atomic(lib::join_path(kept, "config.json"),
                           "{\"PKGMANAGER\":{\"themeChosen\":true,\"theme\":\"ps3\",\"palettes\":{\"ps3\":2}}}");
    const store::Config c = config_in(kept);
    CHECK(c.theme == "ps3" && c.palettes.count("ps3") == 1 && c.palettes.at("ps3") == 2);
}

TEST(app_icon_is_kept_between_launches) {
    const std::string data = lib::join_path(test::temp_dir(), "app-icon");
    lib::make_dirs(data);
    lib::write_file_atomic(lib::join_path(data, "config.json"), "{}");
    CHECK(config_in(data).app_icon == "gamepad-box");
    {
        RestoreServices restore;
        pal::Services services = platform::services();
        DataIn storage(*services.storage, data);
        services.storage = &storage;
        pal::install(services);
        store::Catalog catalog;
        catalog.load();
        catalog.config().app_icon = "box";
        catalog.save_config();
    }
    CHECK(config_in(data).app_icon == "box");
}

TEST(pkgi_settings_are_taken_when_they_appear_and_a_removed_address_stays_removed) {
    const std::string data = lib::join_path(test::temp_dir(), "pkgi-import-data");
    const std::string pkgi = lib::join_path(test::temp_dir(), "pkgi-import-pkgi");
    lib::make_dirs(data);
    lib::make_dirs(pkgi);
    RestoreServices restore;
    pal::Services services = platform::services();
    DataIn storage(*services.storage, data);
    services.storage = &storage;
    pal::install(services);
    const int games = (int)store::Category::Games;
    int saves = 0;
    const auto save = [&saves] { ++saves; };

    store::Config config;
    content::ps3::import_pkgi_lists(config, save, pkgi);
    CHECK(config.content_urls[games].empty() && saves == 0);

    lib::write_file_atomic(lib::join_path(pkgi, "config.txt"), "url_games https://example.com/games.csv\nlanguage en\n");
    content::ps3::import_pkgi_lists(config, save, pkgi);
    CHECK(config.content_urls[games] == "https://example.com/games.csv" && saves == 1);

    config.content_urls[games].clear();
    content::ps3::import_pkgi_lists(config, save, pkgi);
    CHECK(config.content_urls[games].empty() && saves == 1);

    lib::write_file_atomic(lib::join_path(data, "pkgi-imported"), "PKGi-PS3 lists copied once.\n");
    content::ps3::import_pkgi_lists(config, save, pkgi);
    CHECK(config.content_urls[games] == "https://example.com/games.csv" && saves == 2);
}

TEST(pkgi_import_takes_every_list_pkgi_has) {
    const std::string data = lib::join_path(test::temp_dir(), "pkgi-all-data");
    const std::string pkgi = lib::join_path(test::temp_dir(), "pkgi-all-pkgi");
    lib::make_dirs(data);
    lib::make_dirs(pkgi);
    RestoreServices restore;
    pal::Services services = platform::services();
    DataIn storage(*services.storage, data);
    services.storage = &storage;
    pal::install(services);
    const char* const keys[] = {"games", "dlcs", "themes", "avatars", "demos", "updates", "emulators", "apps", "tools"};
    std::string text;
    for (const char* key : keys) text += std::string("url_") + key + " https://example.com/" + key + ".txt\n";
    text += "url https://example.com/unknown.txt\n";
    lib::write_file_atomic(lib::join_path(pkgi, "config.txt"), text);
    lib::write_file_atomic(lib::join_path(pkgi, "pkgi_tools.txt"), "tools list\n");

    store::Config config;
    content::ps3::import_pkgi_lists(config, [] {}, pkgi);
    using store::Category;
    CHECK(config.content_urls[(int)Category::DLC] == "https://example.com/dlcs.txt");
    CHECK(config.content_urls[(int)Category::Updates] == "https://example.com/updates.txt");
    CHECK(config.content_urls[(int)Category::Emulators] == "https://example.com/emulators.txt");
    CHECK(config.content_urls[(int)Category::Apps] == "https://example.com/apps.txt");
    CHECK(config.content_urls[(int)Category::Tools] == "https://example.com/tools.txt");
    CHECK(config.content_urls[(int)Category::Games] == "https://example.com/games.txt");
    CHECK(config.content_urls[(int)Category::Other] == "https://example.com/unknown.txt");
    CHECK(lib::file_exists(lib::join_path(lib::join_path(data, "ContentJSONs"), "pkgi_tools.txt")));
}
