#include <mutex>
#include <string>
#include <vector>

#include "core/fs.h"
#include "core/json.h"
#include "core/text.h"
#include "net/http.h"
#include "pal/services.h"
#include "platform/services.h"
#include "store/catalog.h"
#include "test.h"

namespace {

class LimitStorage final : public pal::Storage {
public:
    LimitStorage(pal::Storage& real, std::string root) : real_(real), root_(std::move(root)) {}
    std::string data_root() override { return root_; }
    std::string assets_root() override { return real_.assets_root(); }
    std::vector<std::string> removable_roots() override { return {}; }

private:
    pal::Storage& real_;
    std::string root_;
};

struct RestoreLimitServices {
    ~RestoreLimitServices() { pal::install(platform::services()); }
};

std::string header_row() { return "Title ID\tRegion\tName\tPKG direct link\tFile Size\n"; }

std::string title_row(int i) {
    const std::string n = std::to_string(1000000 + i).substr(1);
    return "NPUB" + n.substr(1) + "\tUS\tLimit Game " + n + "\thttp://127.0.0.1:9/" + n + ".pkg\t1000\n";
}

std::string db_row(int i) {
    const std::string n = std::to_string(10000 + i).substr(1);
    const std::string content_id = "UP0001-NPUB9" + n + "_00-0000000000000000";
    return content_id + ";0;Kept Game " + n + ";A test entry.;;http://127.0.0.1:9/" + n + ".pkg;1000;\n";
}

store::Item version_item(const std::string& name, const std::string& content_id) {
    store::Item it;
    it.name = name;
    it.title_id = "NPUB00001";
    it.content_id = content_id;
    it.region = "USA";
    it.size = 1;
    return it;
}

}

TEST(list_of_blank_lines_reserves_little_memory) {
    std::string list = header_row() + title_row(1);
    list.append(2000000, '\n');
    std::vector<store::Item> items;
    std::string problem;
    CHECK(store::parse_content(list, store::Category::Games, items, problem));
    CHECK(items.size() == 1);
    CHECK(items.capacity() <= store::kMaxListTitles);

    std::string db = db_row(1);
    db.append(2000000, '\n');
    std::vector<store::Item> db_items;
    CHECK(store::parse_content(db, store::Category::Games, db_items, problem));
    CHECK(db_items.size() == 1);
    CHECK(db_items.capacity() <= store::kMaxListTitles);
}

TEST(list_keeps_only_the_first_titles_past_the_limit) {
    std::string list = header_row();
    const int rows = (int)store::kMaxListTitles + 25;
    list.reserve((size_t)rows * 64);
    for (int i = 0; i < rows; ++i) list += title_row(i);
    std::vector<store::Item> items;
    std::string problem;
    CHECK(store::parse_content(list, store::Category::Games, items, problem));
    CHECK(items.size() == store::kMaxListTitles);
    CHECK(problem.find("25") != std::string::npos);
}

TEST(versions_group_a_long_chain_without_deep_recursion) {
    const int k = 300000;
    std::vector<store::Item> items;
    items.reserve((size_t)k * 2);
    auto content_id = [](int i) { return "UP0001-NPUB00001_00-" + std::to_string(1000000000000000ll + i); };
    for (int i = 0; i < k; ++i) items.push_back(version_item("Chain Unique " + std::to_string(i), content_id(i)));
    for (int i = 0; i < k; ++i) items.push_back(version_item("Chain Shared", content_id(i)));
    store::group_versions(items);
    size_t shown = 0;
    for (const store::Item& it : items)
        if (!it.other_version) ++shown;
    CHECK(shown == 1);
}

TEST(json_refuses_more_values_than_its_budget) {
    bool ok = false;
    std::string small = "[";
    for (int i = 0; i < 1000; ++i) small += i ? ",[]" : "[]";
    small += "]";
    CHECK(lib::Json::parse(small, &ok).size() == 1000 && ok);

    std::string bomb = "{\"x\":[";
    bomb.reserve(lib::Json::kMaxValues * 3 + 64);
    for (size_t i = 0; i < lib::Json::kMaxValues + 10; ++i) bomb += i ? ",[]" : "[]";
    bomb += "]}";
    ok = true;
    lib::Json::parse(bomb, &ok);
    CHECK(!ok);
}

TEST(list_that_does_not_parse_is_not_saved_and_the_old_copy_stays) {
    const std::string data = lib::join_path(test::temp_dir(), "list-limits-data");
    const std::string lists = lib::join_path(data, "ContentJSONs");
    lib::make_dirs(lists);
    const std::string url = "http://limits.test/games.txt";
    CHECK(lib::write_file_atomic(lib::join_path(data, "config.json"),
                                 "{\"PREFERENCES\":{\"APPLICATION\":{\"populateViaWeb\":true},"
                                 "\"CONTENT_URLS\":{\"games\":\"" + url + "\"}}}"));
    static std::mutex lock;
    static std::string served;
    static std::string etag;
    lib::http_register_local_request("http://limits.test", [](const std::string&, const lib::RequestHeaders&,
                                                              lib::HttpRawResult& head, std::string& body) {
        std::lock_guard<std::mutex> l(lock);
        head.status = 200;
        head.etag = etag;
        head.content_type = "text/plain";
        body = served;
    });
    RestoreLimitServices restore;
    pal::Services services = platform::services();
    LimitStorage storage(*services.storage, data);
    services.storage = &storage;
    pal::install(services);
    const std::string web_copy = lib::join_path(lists, "GAMES.web.json");

    served = "{\"DATA\": this is not a list";
    etag = "\"bad1\"";
    store::Catalog broken;
    broken.load();
    CHECK(broken.items(store::Category::Games).empty());
    CHECK(!broken.problems().empty());
    CHECK(!lib::file_exists(web_copy));

    served = db_row(1) + db_row(2);
    etag = "\"good\"";
    store::Catalog good;
    good.load(true);
    CHECK(good.items(store::Category::Games).size() == 2);
    std::string kept;
    CHECK(lib::read_file(web_copy, kept) && kept == served);

    const std::string good_body = served;
    served = "{\"DATA\": still not a list";
    etag = "\"bad2\"";
    store::Catalog later;
    later.load(true);
    CHECK(later.items(store::Category::Games).size() == 2);
    CHECK(!later.problems().empty());
    CHECK(lib::read_file(web_copy, kept) && kept == good_body);

    store::Catalog restart;
    restart.load();
    CHECK(restart.items(store::Category::Games).size() == 2);
}

namespace {

struct LocalLists {
    std::string data, lists;
    explicit LocalLists(const std::string& name) {
        data = lib::join_path(test::temp_dir(), name);
        lists = lib::join_path(data, "ContentJSONs");
        lib::remove_tree(data);
        lib::make_dirs(lists);
        lib::write_file_atomic(lib::join_path(data, "config.json"), "{\"PREFERENCES\":{\"CONTENT_URLS\":{}}}");
    }
    void write(const char* file, const std::string& body) const {
        CHECK(lib::write_file_atomic(lib::join_path(lists, file), body));
    }
};

std::string rows(int first, int count) {
    std::string list = header_row();
    for (int i = first; i < first + count; ++i) list += title_row(i);
    return list;
}

bool has_problem(const store::Catalog& cat, const std::string& part) {
    for (const auto& p : cat.problems())
        if (p.find(part) != std::string::npos) return true;
    return false;
}

}

TEST(catalog_budget_keeps_ps3_games_and_leaves_out_later_lists) {
    LocalLists local("catalog-budget-data");
    local.write("GAMES.json", rows(1, 2000));
    RestoreLimitServices restore;
    pal::Services services = platform::services();
    LimitStorage storage(*services.storage, local.data);
    services.storage = &storage;
    pal::Limits limits = pal::limits();
    services.limits = &limits;
    pal::install(services);

    store::Catalog games_only;
    games_only.load();
    CHECK(games_only.items(store::Category::Games).size() == 2000);
    const size_t games_bytes = games_only.memory_bytes();
    CHECK(games_bytes > 0 && !games_only.titles_left_out());

    local.write("PS1.json", rows(10000, 2000));
    local.write("DLC.json", rows(20000, 2000));
    limits.catalog_budget_bytes = games_bytes + games_bytes / 4;
    store::Catalog budgeted;
    budgeted.load();
    CHECK(budgeted.items(store::Category::Games).size() == 2000);
    const size_t ps1 = budgeted.items(store::Category::PS1).size();
    CHECK(ps1 > 0 && ps1 < 2000);
    CHECK(budgeted.items(store::Category::DLC).empty());
    CHECK(budgeted.titles_left_out() && !budgeted.out_of_memory());
    CHECK(has_problem(budgeted, "PS1: " + std::to_string(2000 - ps1) + " titles left out"));
    CHECK(has_problem(budgeted, "DLC: left out"));
    CHECK(budgeted.memory_bytes() <= limits.catalog_budget_bytes + 4096);

    limits.catalog_budget_bytes = 0;
    store::Catalog unlimited;
    unlimited.load();
    CHECK(unlimited.items(store::Category::PS1).size() == 2000 && unlimited.items(store::Category::DLC).size() == 2000);
    CHECK(!unlimited.titles_left_out());
}

TEST(multiple_lists_in_one_category_share_the_catalog_budget) {
    LocalLists local("same-category-budget");
    local.write("EMULATORS.json", rows(1, 1000));
    RestoreLimitServices restore;
    pal::Services services = platform::services();
    LimitStorage storage(*services.storage, local.data);
    services.storage = &storage;
    pal::Limits limits = pal::limits();
    services.limits = &limits;
    pal::install(services);
    store::Catalog original;
    original.load();
    limits.catalog_budget_bytes = original.memory_bytes() * 3 / 2;
    lib::make_dirs(lib::join_path(local.lists, "emulators"));
    local.write("emulators/extra.tsv", rows(10001, 1000));
    store::Catalog merged;
    merged.load();
    const auto& items = merged.items(store::Category::Emulators);
    CHECK(items.size() > 1000 && items.size() < 2000);
    CHECK(merged.titles_left_out() && !merged.out_of_memory());
    CHECK(merged.memory_bytes() <= limits.catalog_budget_bytes + 4096);
}

TEST(json_list_past_the_platform_cap_is_refused) {
    LocalLists local("json-cap-data");
    std::string json = "{\"DATA\":{";
    for (int i = 0; i < 40; ++i)
        json += std::string(i ? "," : "") + "\"http://127.0.0.1:9/" + std::to_string(i) +
                ".pkg\":{\"title_id\":\"NPUB3" + std::to_string(1000 + i) + "\",\"name\":\"Json Game\",\"size\":1000}";
    json += "}}";
    local.write("DLC.json", json);
    RestoreLimitServices restore;
    pal::Services services = platform::services();
    LimitStorage storage(*services.storage, local.data);
    services.storage = &storage;
    pal::Limits limits = pal::limits();
    limits.json_list_max_bytes = json.size() - 1;
    services.limits = &limits;
    pal::install(services);
    store::Catalog capped;
    capped.load();
    CHECK(capped.items(store::Category::DLC).empty());
    CHECK(has_problem(capped, "too large for a JSON list"));
    limits.json_list_max_bytes = json.size();
    store::Catalog fits;
    fits.load();
    CHECK(fits.items(store::Category::DLC).size() == 40);
}

TEST(games_split_appends_classics_after_the_platform_list_in_order) {
    LocalLists local("games-split-data");
    local.write("PS1.json", rows(30000, 3));
    local.write("GAMES.json", header_row() + title_row(1) +
                                  "NPUJ00143\tUS\tCrash Bandicoot (PSX)\thttp://127.0.0.1:9/c.pkg\t1000\n" +
                                  title_row(2) + "NPUJ00001\tUS\tFinal Fantasy VII\thttp://127.0.0.1:9/f.pkg\t1000\n");
    RestoreLimitServices restore;
    pal::Services services = platform::services();
    LimitStorage storage(*services.storage, local.data);
    services.storage = &storage;
    pal::install(services);
    store::Catalog cat;
    cat.load();
    const auto& games = cat.items(store::Category::Games);
    const auto& ps1 = cat.items(store::Category::PS1);
    CHECK(games.size() == 2 && ps1.size() == 5);
    if (games.size() == 2 && ps1.size() == 5) {
        CHECK(games[0].title_id == "NPUB00001" && games[1].title_id == "NPUB00002");
        CHECK(ps1[3].title_id == "NPUJ00143" && ps1[4].title_id == "NPUJ00001");
        CHECK(ps1[3].category == store::Category::PS1 && games[0].category == store::Category::Games);
    }
}

TEST(pkgi_rows_without_a_size_are_kept_with_an_unknown_size) {
    const std::string db = "UP0001-NPUB90001_00-0000000000000000;0;No Size;;;http://127.0.0.1:9/a.pkg;0;\n"
                           "UP0001-NPUB90002_00-0000000000000000;0;Sized;;;http://127.0.0.1:9/b.pkg;1000;\n"
                           "UP0001-NPUB90003_00-0000000000000000;0;No Link;;;MISSING;1000;\n";
    std::vector<store::Item> items;
    std::string problem;
    CHECK(store::parse_content(db, store::Category::Games, items, problem));
    CHECK(items.size() == 2);
    CHECK(items[0].size == 0 && !items[0].size_exact);
    CHECK(items[1].size == 1000 && items[1].size_exact);
    CHECK(problem.find("1 entries") != std::string::npos);

    std::vector<store::Item> tsv;
    CHECK(store::parse_content(header_row() + "NPUB90004\tUS\tNo Size\thttp://127.0.0.1:9/c.pkg\t\n",
                               store::Category::Games, tsv, problem));
    CHECK(tsv.size() == 1 && tsv[0].size == 0 && !tsv[0].size_exact);
}

TEST(pkgi_rows_with_no_name_or_a_banner_id_are_skipped) {
    const std::string db = "EP0002-NPEB00964_00-????????????????;0;(no name found) EP0002-NPEB00964_00;;;http://127.0.0.1:9/a.pkg;0;\n"
                           "AR9999-\x01" "Banner\x01_00-BANNERPINNEDMSG0;0;\x01 WELCOME;;;http://\x01;0;\n"
                           "EP9000-NPEE00004_00-GWIPEOUTPSG00001;0;WipEout;;;http://127.0.0.1:9/b.pkg;0;\n"
                           "EP9000-NPEA00004_00-????????????????;0;Lemming Full Game;;;http://127.0.0.1:9/c.pkg;0;\n";
    std::vector<store::Item> items;
    std::string problem;
    CHECK(store::parse_content(db, store::Category::Other, items, problem));
    CHECK(items.size() == 2 && items[0].name == "WipEout" && items[1].name == "Lemming Full Game");
    CHECK(problem.find("2 entries") != std::string::npos);

    std::vector<store::Item> games;
    CHECK(store::parse_content(db, store::Category::Games, games, problem));
    CHECK(games.size() == 3);
}
