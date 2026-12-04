#include <algorithm>
#include <mutex>
#include <string>
#include <vector>

#include "core/fs.h"
#include "core/text.h"
#include "net/http.h"
#include "pal/services.h"
#include "platform/services.h"
#include "store/catalog.h"
#include "test.h"

namespace {

class ListStorage final : public pal::Storage {
public:
    ListStorage(pal::Storage& real, std::string root) : real_(real), root_(std::move(root)) {}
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

struct ListServer {
    std::mutex lock;
    std::string etag = "\"v1\"";
    std::string body;
    int bodies_sent = 0;
    int not_modified = 0;
    std::vector<std::string> if_none_match;
};

std::string pkgi_line(int i) {
    const std::string n = std::to_string(10000 + i).substr(1);
    const std::string content_id = "UP0001-NPUB9" + n + "_00-000000000000000" + std::to_string(i % 10);
    return content_id + ";0;List Game " + n + ";A test entry.;0123456789ABCDEF0123456789ABCDEF;" +
           "http://127.0.0.1:9/pkg/" + content_id + ".pkg;" + std::to_string(100000000 + i) + ";\n";
}

std::string pkgi_list(int count) {
    std::string list;
    for (int i = 0; i < count; ++i) list += pkgi_line(i);
    return list;
}

std::vector<std::string> names_in(const std::string& dir) {
    std::vector<lib::DirEntry> entries;
    lib::list_dir(dir, entries, false);
    std::vector<std::string> names;
    for (const auto& e : entries) names.push_back(e.name);
    std::sort(names.begin(), names.end());
    return names;
}

}

TEST(list_refresh_sends_its_version_and_cleans_up) {
    const std::string data = lib::join_path(test::temp_dir(), "list-refresh-data");
    const std::string lists = lib::join_path(data, "ContentJSONs");
    lib::make_dirs(lists);
    const std::string url = "http://lists.test/pkgi_games.txt";
    CHECK(lib::write_file_atomic(lib::join_path(data, "config.json"),
                                 "{\"PREFERENCES\":{\"APPLICATION\":{\"populateViaWeb\":true},"
                                 "\"CONTENT_URLS\":{\"games\":\"" + url + "\"}}}"));

    static ListServer server;
    server.body = pkgi_list(3);
    lib::http_register_local_request("http://lists.test", [](const std::string&, const lib::RequestHeaders& headers,
                                                             lib::HttpRawResult& head, std::string& body) {
        std::lock_guard<std::mutex> l(server.lock);
        std::string asked;
        for (const auto& h : headers)
            if (lib::lower(h.first) == "if-none-match") asked = h.second;
        server.if_none_match.push_back(asked);
        head.etag = server.etag;
        if (!asked.empty() && asked == server.etag) {
            head.status = 304;
            ++server.not_modified;
            return;
        }
        head.status = 200;
        head.content_type = "text/plain";
        body = server.body;
        ++server.bodies_sent;
    });

    RestoreServices restore;
    pal::Services services = platform::services();
    ListStorage storage(*services.storage, data);
    services.storage = &storage;
    pal::install(services);

    store::Catalog first;
    first.load();
    CHECK(first.items(store::Category::Games).size() == 3);
    CHECK(lib::file_exists(lib::join_path(lists, "GAMES.web.meta")));
    std::string meta;
    CHECK(lib::read_file(lib::join_path(lists, "GAMES.web.meta"), meta) && meta.find("v1") != std::string::npos);

    CHECK(!store::Catalog::lists_changed(first.config(), data));

    const int sent = server.bodies_sent;
    store::Catalog same;
    same.load(true);
    CHECK(!server.if_none_match.empty() && server.if_none_match.back() == "\"v1\"");
    CHECK(server.not_modified == 1 && server.bodies_sent == sent);
    CHECK(!same.refresh_changed() && same.items(store::Category::Games).size() == 3);

    server.etag = "\"v2\"";
    server.body = pkgi_list(4);
    CHECK(store::Catalog::lists_changed(same.config(), data));
    store::Catalog changed;
    changed.load(true);
    CHECK(changed.refresh_changed() && changed.items(store::Category::Games).size() == 4);
    CHECK(changed.refresh_changes().size() == 1 &&
          changed.refresh_changes()[0].find("1 new") != std::string::npos);
    CHECK(lib::read_file(lib::join_path(lists, "GAMES.web.meta"), meta) && meta.find("v2") != std::string::npos);
    CHECK(!store::Catalog::lists_changed(changed.config(), data));

    const std::vector<std::string> expected{"GAMES.web.json", "GAMES.web.meta", "GAMES.web.url"};
    CHECK(names_in(lists) == expected);
}
