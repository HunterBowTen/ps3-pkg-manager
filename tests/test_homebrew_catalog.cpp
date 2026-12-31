#include <string>
#include <vector>

#include "core/fs.h"
#include "pal/services.h"
#include "platform/services.h"
#include "store/catalog.h"
#include "store/endpoints.h"
#include "test.h"

namespace {

const char* kResolvedList = R"({"DATA": {
  "https://github.com/bucanero/pkgi-ps3/releases/download/v1.3.0/pkgi-ps3.pkg": {
    "title_id": "NP00PKGI3", "content_id": "UP0001-NP00PKGI3_00-0000000000000000", "region": "ALL",
    "name": "PKGi", "version": "1.3.0", "app_ver": "01.30", "size": 1709152, "homebrew_category": "Utilities", "featured": true,
    "sha256": "0D23CF2C0A7845E0C046AB8E314FDBC852D2C111FD2E1FDFDACA73F3ED0776D2",
    "release_date": "2025-12-20", "developer": "bucanero"},
  "https://github.com/someone/app/releases/download/v2/app.pkg": {
    "title_id": "APPS00001", "name": "Unresolved app", "size": 1000, "sha256": "not-a-checksum"}
}})";

const store::Item* named(const std::vector<store::Item>& items, const std::string& name) {
    for (const auto& it : items)
        if (it.name == name) return &it;
    return nullptr;
}

}

TEST(homebrew_list_carries_checksum_and_package_version) {
    std::vector<store::Item> items;
    std::string problem;
    CHECK(store::parse_content(kResolvedList, store::Category::Homebrew, items, problem));
    const store::Item* pkgi = named(items, "PKGi");
    CHECK(pkgi != nullptr);
    if (!pkgi) return;
    CHECK(pkgi->details().sha256 == "0d23cf2c0a7845e0c046ab8e314fdbc852d2c111fd2e1fdfdaca73f3ed0776d2");
    CHECK(pkgi->details().featured);
    CHECK(pkgi->details().package_version == "01.30");
    const store::Item* other = named(items, "Unresolved app");
    CHECK(other != nullptr);
    if (other) CHECK(other->details().sha256.empty());
}

TEST(resolved_homebrew_entries_skip_the_console_github_lookup) {
    std::vector<store::Item> items;
    std::string problem;
    CHECK(store::parse_content(kResolvedList, store::Category::Homebrew, items, problem));
    const store::Item* pkgi = named(items, "PKGi");
    const store::Item* other = named(items, "Unresolved app");
    CHECK(pkgi && other);
    if (!pkgi || !other) return;
    CHECK(pkgi->details().github_repo.empty());
    CHECK(!pkgi->details().latest_release_date.empty());
    CHECK(other->details().github_repo == "someone/app");
}

TEST(built_in_homebrew_catalog_is_offered_once) {
    store::Config fresh;
    CHECK(store::offer_homebrew_catalog(fresh));
    CHECK(fresh.content_urls[(int)store::Category::Homebrew] == store::endpoints::kHomebrewCatalog);
    CHECK(fresh.homebrew_catalog_offered);

    fresh.content_urls[(int)store::Category::Homebrew].clear();
    CHECK(!store::offer_homebrew_catalog(fresh));
    CHECK(fresh.content_urls[(int)store::Category::Homebrew].empty());

    store::Config own_list;
    own_list.content_urls[(int)store::Category::Homebrew] = "https://example.org/mine.json";
    CHECK(!store::offer_homebrew_catalog(own_list));
    CHECK(own_list.content_urls[(int)store::Category::Homebrew] == "https://example.org/mine.json");
    CHECK(own_list.homebrew_catalog_offered);

    store::Config offline;
    offline.content_urls[(int)store::Category::Games] = "https://example.org/games.json";
    CHECK(store::offer_homebrew_catalog(offline));
}

namespace {

class DataAt final : public pal::Storage {
public:
    DataAt(pal::Storage& real, std::string root) : real_(real), root_(std::move(root)) {}
    std::string data_root() override { return root_; }
    std::string assets_root() override { return real_.assets_root(); }
    std::vector<std::string> removable_roots() override { return {}; }

private:
    pal::Storage& real_;
    std::string root_;
};

}

TEST(built_in_homebrew_catalog_leaves_a_local_homebrew_list_alone) {
    const std::string root = lib::join_path(test::temp_dir(), "homebrew-own-list");
    const std::string dir = lib::join_path(root, "ContentJSONs");
    CHECK(lib::make_dirs(dir));
    CHECK(lib::write_file_atomic(lib::join_path(dir, "HOMEBREW.json"), "{\"DATA\": {}}"));
    pal::Services services = platform::services();
    DataAt storage(*services.storage, root);
    services.storage = &storage;
    pal::install(services);
    store::Config local;
    const bool offered = store::offer_homebrew_catalog(local);
    pal::install(platform::services());
    CHECK(!offered);
    CHECK(local.content_urls[(int)store::Category::Homebrew].empty());
}

TEST(homebrew_titles_sharing_a_title_id_are_marked) {
    const std::string root = lib::join_path(test::temp_dir(), "homebrew-shared-ids");
    const std::string dir = lib::join_path(root, "ContentJSONs");
    CHECK(lib::make_dirs(dir));
    CHECK(lib::write_file_atomic(lib::join_path(dir, "HOMEBREW.json"), R"({"DATA": {
      "https://x/a.pkg": {"title_id": "MNLT00001", "name": "Moonlight", "size": 1, "app_ver": "01.00"},
      "https://x/b.pkg": {"title_id": "MNLT00001", "name": "Moonlight fork", "size": 1, "app_ver": "02.00"},
      "https://x/c.pkg": {"title_id": "SOLO00001", "name": "Solo", "size": 1, "app_ver": "01.00"}
    }})"));
    pal::Services services = platform::services();
    DataAt storage(*services.storage, root);
    services.storage = &storage;
    pal::install(services);
    store::Catalog catalog;
    catalog.load();
    pal::install(platform::services());
    int shared = 0, solo = 0;
    for (const auto& it : catalog.items(store::Category::Homebrew)) {
        if (it.title_id == "MNLT00001") shared += it.details().shared_title_id ? 1 : 0;
        if (it.title_id == "SOLO00001") solo += it.details().shared_title_id ? 1 : 0;
    }
    CHECK(shared == 2);
    CHECK(solo == 0);
}

TEST(homebrew_store_ranks_order_popularity) {
    const char* list = R"({"DATA": {
      "https://x/a.pkg": {"title_id": "AAAA00001", "name": "Top", "size": 1, "month_rank": 1, "new_rank": 2,
                          "downloads": 500},
      "https://x/b.pkg": {"title_id": "AAAA00002", "name": "Busy", "size": 1, "downloads": 900000},
      "https://x/c.pkg": {"title_id": "AAAA00003", "name": "Quiet", "size": 1, "downloads": "lots", "month_rank": -3}
    }})";
    std::vector<store::Item> items;
    std::string problem;
    CHECK(store::parse_content(list, store::Category::Homebrew, items, problem));
    const store::Item* top = named(items, "Top");
    const store::Item* busy = named(items, "Busy");
    const store::Item* quiet = named(items, "Quiet");
    CHECK(top && busy && quiet);
    if (!top || !busy || !quiet) return;
    CHECK(top->details().month_rank == 1 && top->details().new_rank == 2);
    CHECK(quiet->details().month_rank == 0 && quiet->details().downloads == 0);
    CHECK(store::homebrew_popularity(top->details()) > store::homebrew_popularity(busy->details()));
    CHECK(store::homebrew_popularity(busy->details()) == 900000);
    CHECK(store::homebrew_popularity(quiet->details()) == 0);
}
