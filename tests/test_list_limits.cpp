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
