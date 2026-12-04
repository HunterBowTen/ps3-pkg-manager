#include <stdio.h>

#include <string>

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

std::string settings_in(const std::string& data) {
    RestoreServices restore;
    pal::Services services = platform::services();
    DataIn storage(*services.storage, data);
    services.storage = &storage;
    pal::install(services);
    store::Catalog catalog;
    catalog.load();
    const store::Config& c = catalog.config();
    std::string regions;
    for (const auto& r : c.regions) regions += r + ",";
    return "sort=" + c.sort + " asc=" + std::to_string(c.ascending) + " regions=" + regions +
           " theme=" + c.theme + " music=" + c.music + " vol=" + std::to_string(c.music_volume) +
           " fx=" + std::to_string(c.sound_effects) + " cols=" + std::to_string(c.grid_columns) +
           " conn=" + std::to_string(c.connections) + " covers=" + std::to_string(c.auto_cache_covers) +
           " bg=" + c.background + " lang=" + c.language + " installed=" + std::to_string(c.only_installed) +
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
    CHECK(first.find(" music=ambient ") != std::string::npos);
}
