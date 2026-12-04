#include "store/catalog.h"
#include "test.h"

namespace {

store::Item item(const char* name, const char* id, const char* content, const char* region, uint64_t size,
                 const char* release = "") {
    store::Item it;
    it.name = name;
    it.title_id = id;
    it.content_id = content;
    it.region = region;
    it.size = size;
    it.release = release;
    return it;
}

}

TEST(version_key_drops_tags_and_punctuation) {
    CHECK(store::version_key("SUPER STARDUST HD (EU)") == "superstardusthd");
    CHECK(store::version_key("Super Stardust HD (EU)") == "superstardusthd");
    CHECK(store::version_key("The Unfinished Swan (App Version 2.00) (Trial to Full) (EU)") == "theunfinishedswan");
    CHECK(store::version_key("Buzz!\xE2\x84\xA2 (EU)") == "buzz");
    CHECK(store::version_key("Tekken 5: Dark Resurrection Online (EU)") != store::version_key("Tekken 5 - Dark Resurrection (EU)"));
}

TEST(versions_group_by_name_and_content_id_in_one_region) {
    std::vector<store::Item> items{
        item("Warhawk (EU)", "NPEA00017", "EP9000-NPEA00017_00-WARHAWK000000001", "EUR", 874, "2018-10-18"),
        item("Warhawk (EU)", "NPEA00017", "EP9000-NPEA00017_00-WARHAWK000000001", "EUR", 835, "2020-01-27"),
        item("Warhawk (US)", "NPUA80077", "UP9000-NPUA80077_00-WARHAWK000000001", "USA", 900, "2020-01-27"),
        item("Flower (EU)", "NPEA00094", "EP9000-NPEA00094_00-FLOWER0000000001", "EUR", 657, "2017-11-28"),
        item("Flower (EU)", "NPEA00250", "EP9000-NPEA00250_00-FLOWERFULL000001", "EUR", 816, ""),
        item("Swan (App Version 2.00) (Trial to Full) (EU)", "NPEA00395", "EP9000-NPEA00395_00-SWAN000000000001",
             "EUR", 1704, "2020-01-06"),
        item("Swan (App Version 1.00) (EU)", "NPEA00395", "EP9000-NPEA00395_00-SWAN000000000002", "EUR", 1656,
             "2020-01-27"),
        item("Journey (EU)", "NPEA00321", "EP9000-NPEA00321_00-JOURNEY000000001", "EUR", 1000),
    };
    store::group_versions(items);
    CHECK(!items[1].other_version && items[0].other_version);
    CHECK(items[1].details().versions.size() == 1 && items[1].details().versions[0] == 0);
    CHECK(!items[2].other_version && items[2].details().versions.empty());
    CHECK(!items[3].other_version && items[4].other_version);
    CHECK(!items[6].other_version && items[5].other_version);
    CHECK(!items[7].other_version && items[7].details().versions.empty());
}

TEST(apps_leave_the_games_tab) {
    CHECK(store::is_app(item("Youtube PS3 (EU)", "NPEB01229", "", "EUR", 1)));
    CHECK(store::is_app(item("Netflix (EU)", "NPEB00874", "", "EUR", 1)));
    CHECK(store::is_app(item("Mubi (US)", "NPUP31347", "", "USA", 1)));
    CHECK(store::is_app(item("Headset Companion App (US)", "NPUO00025", "", "USA", 1)));
    CHECK(store::is_app(item("BrewStore", "STOR00001", "", "USA", 1)));
    CHECK(store::is_app(item("PKG228000", "PKG228000", "", "USA", 1)));
    CHECK(store::is_app(item("PKG Manager", "PKG228000", "", "USA", 1)));
    CHECK(store::is_app(item("webMAN MOD 1 47 50 Installer", "UPDWEBMOD", "", "USA", 1)));
    CHECK(!store::is_app(item("Warhawk (EU)", "NPEA00017", "", "EUR", 1)));
    CHECK(!store::is_app(item("Perplexed Puzzles (EU)", "NPEB00001", "", "EUR", 1)));
    CHECK(!store::is_app(item("Grand Theft Auto: Liberty City Stories (US)", "ULUS10041", "", "USA", 1)));
    CHECK(!store::is_app(item("Siren (ASIA)", "-NPHC0000", "", "ASIA", 1)));
}

TEST(list_refresh_diff_counts_new_changed_removed) {
    std::vector<store::Item> before{
        item("A (EU)", "NPEA00001", "EP0001-NPEA00001_00-AAAAAAAAAAAAAAAA", "EUR", 10),
        item("B (EU)", "NPEA00002", "EP0001-NPEA00002_00-BBBBBBBBBBBBBBBB", "EUR", 20),
        item("C (EU)", "NPEA00003", "EP0001-NPEA00003_00-CCCCCCCCCCCCCCCC", "EUR", 30),
    };
    std::vector<store::Item> after = before;
    after[1].size = 21;
    after.erase(after.begin() + 2);
    after.push_back(item("D (EU)", "NPEA00004", "EP0001-NPEA00004_00-DDDDDDDDDDDDDDDD", "EUR", 40));
    const store::ListDiff d = store::diff_lists(before, after);
    CHECK(d.added == 1 && d.changed == 1 && d.removed == 1 && d.same == 1);
    const store::ListDiff none = store::diff_lists(before, before);
    CHECK(none.added == 0 && none.changed == 0 && none.removed == 0 && none.same == 3);
}

TEST(titles_without_details_hold_none) {
    const std::string list = R"({"DATA": {
        "http://h/a.pkg": {"title_id": "NPUB00001", "name": "Plain", "size": 1, "region": "USA"},
        "http://h/b.pkg": {"title_id": "NPUB00002", "name": "Described", "size": 2, "region": "USA",
                           "description": "A game.", "homebrew_category": "media"}}})";
    std::vector<store::Item> items;
    std::string problem;
    CHECK(store::parse_content(list, store::Category::Games, items, problem) && items.size() == 2);
    if (items.size() != 2) return;
    const store::Item& plain = items[0].name == "Plain" ? items[0] : items[1];
    const store::Item& described = items[0].name == "Plain" ? items[1] : items[0];
    CHECK(!plain.has_details() && plain.details().description.empty() && plain.details().homebrew_category == "Other");
    CHECK(described.has_details() && described.details().description == "A game." &&
          described.details().homebrew_category == "Media");
    store::group_versions(items);
    CHECK(!plain.has_details());
    store::Item copy = described;
    copy.edit_details().description = "Changed.";
    CHECK(described.details().description == "A game." && copy.details().description == "Changed.");
    store::Item moved = std::move(copy);
    CHECK(moved.details().description == "Changed.");
    CHECK(store::item_heap_bytes(described) > store::item_heap_bytes(plain));
}
