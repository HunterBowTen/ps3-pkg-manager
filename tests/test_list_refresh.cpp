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

TEST(imported_tab_separated_list_survives_a_missing_web_list) {
    const std::string data = lib::join_path(test::temp_dir(), "imported-list-fallback");
    const std::string lists = lib::join_path(data, "ContentJSONs");
    lib::make_dirs(lists);
    CHECK(lib::write_file_atomic(lib::join_path(data, "config.json"),
                                 "{\"PREFERENCES\":{\"CONTENT_URLS\":{\"games\":\"http://missing.test/games\"}}}"));
    CHECK(lib::write_file_atomic(lib::join_path(lists, "pkgi_games.txt"),
                                 "contentid\ttype\tname\tdescription\trap\turl\tsize\tchecksum\n"
                                 "UP0001-NPUB90001_00-0000000000000001\t1\tExample\t\t\thttp://example.org/a.pkg\t42\t\n"));
    lib::http_register_local_request("http://missing.test", [](const std::string&, const lib::RequestHeaders&,
                                                               lib::HttpRawResult& head, std::string&) {
        head.status = 404;
    });
    RestoreServices restore;
    pal::Services services = platform::services();
    ListStorage storage(*services.storage, data);
    services.storage = &storage;
    pal::install(services);
    store::Catalog catalog;
    catalog.load();
    CHECK(!catalog.problems().empty());
    CHECK(catalog.items(store::Category::Games).size() == 1);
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

    const int sent = server.bodies_sent;
    store::Catalog same;
    same.load(true);
    CHECK(!server.if_none_match.empty() && server.if_none_match.back() == "\"v1\"");
    CHECK(server.not_modified == 1 && server.bodies_sent == sent);
    CHECK(!same.refresh_changed() && same.items(store::Category::Games).size() == 3);

    server.etag = "\"v2\"";
    server.body = pkgi_list(4);
    store::Catalog changed;
    auto lists_done = std::make_shared<std::atomic<int>>(0);
    changed.report_progress(lists_done);
    changed.load(true);
    CHECK(lists_done->load() == (int)store::Category::Count);
    CHECK(changed.refresh_changed() && changed.items(store::Category::Games).size() == 4);
    CHECK(changed.refresh_changes().size() == 1 &&
          changed.refresh_changes()[0].find("1 new") != std::string::npos);
    CHECK(lib::read_file(lib::join_path(lists, "GAMES.web.meta"), meta) && meta.find("v2") != std::string::npos);

    const std::vector<std::string> expected{"GAMES.web.json", "GAMES.web.meta", "GAMES.web.url"};
    CHECK(names_in(lists) == expected);
}

TEST(saved_list_is_checked_again_once_it_is_old) {
    const std::string data = lib::join_path(test::temp_dir(), "list-sync-data");
    const std::string lists = lib::join_path(data, "ContentJSONs");
    lib::make_dirs(lists);
    const std::string url = "http://sync.test/pkgi_games.txt";
    CHECK(lib::write_file_atomic(lib::join_path(data, "config.json"),
                                 "{\"PREFERENCES\":{\"CONTENT_URLS\":{\"games\":\"" + url + "\"}}}"));
    struct State {
        std::string etag = "\"v1\"", body = pkgi_list(2);
        int requests = 0, bodies = 0;
        bool down = false;
    };
    auto state = std::make_shared<State>();
    lib::http_register_local_request("http://sync.test", [state](const std::string&, const lib::RequestHeaders& headers,
                                                                 lib::HttpRawResult& head, std::string& body) {
        ++state->requests;
        if (state->down) {
            head.status = 503;
            return;
        }
        head.etag = state->etag;
        for (const auto& h : headers)
            if (lib::lower(h.first) == "if-none-match" && h.second == state->etag) {
                head.status = 304;
                return;
            }
        head.status = 200;
        head.content_type = "text/plain";
        body = state->body;
        ++state->bodies;
    });
    RestoreServices restore;
    pal::Services services = platform::services();
    ListStorage storage(*services.storage, data);
    services.storage = &storage;
    pal::install(services);
    const std::string meta_path = lib::join_path(lists, "GAMES.web.meta");
    const auto make_old = [&](const std::string& etag) {
        CHECK(lib::write_file_atomic(meta_path, "{\"etag\":\"\\\"" + etag + "\\\"\",\"last_modified\":\"\",\"checked\":1000}"));
    };
    const auto checked = [&] {
        std::string meta;
        lib::read_file(meta_path, meta);
        return (long long)lib::Json::parse(meta)["checked"].integer(0);
    };

    store::Catalog first;
    first.load();
    CHECK(first.items(store::Category::Games).size() == 2 && state->requests == 1);
    CHECK(checked() > 1000);

    store::Catalog fresh;
    fresh.load();
    CHECK(fresh.items(store::Category::Games).size() == 2 && state->requests == 1);

    make_old("v1");
    store::Catalog unchanged;
    unchanged.load();
    CHECK(unchanged.items(store::Category::Games).size() == 2);
    CHECK(state->requests == 2 && state->bodies == 1 && checked() > 1000);

    make_old("v1");
    state->etag = "\"v2\"";
    state->body = pkgi_list(5);
    store::Catalog newer;
    newer.load();
    CHECK(newer.items(store::Category::Games).size() == 5 && newer.problems().empty());
    CHECK(state->bodies == 2 && checked() > 1000);

    make_old("v2");
    state->down = true;
    store::Catalog offline;
    offline.load();
    CHECK(offline.items(store::Category::Games).size() == 5 && offline.problems().empty());
    CHECK(checked() == 1000);
}

TEST(multiple_sources_merge_and_refresh_independently) {
    const auto data = lib::join_path(test::temp_dir(), "multi-source");
    const auto folder = lib::join_path(data, "ContentJSONs");
    lib::make_dirs(folder);
    RestoreServices restore;
    pal::Services services = platform::services();
    ListStorage storage(*services.storage, data);
    services.storage = &storage;
    pal::install(services);
    const auto category = store::Category::Emulators;
    const std::string a = "http://multiple.test/a", b = "http://multiple.test/b";
    struct State {
        int first = 0, second = 0;
        bool refresh = false, validator = false;
    };
    auto state = std::make_shared<State>();
    lib::http_register_local_request("http://multiple.test", [=](const std::string& url, const lib::RequestHeaders& headers,
                                                                lib::HttpRawResult& head, std::string& body) {
        head.status = 200;
        head.content_type = "text/plain";
        if (url == a) {
            ++state->first;
            head.etag = "\"primary\"";
            if (state->refresh) head.status = 404;
            else body = pkgi_list(2);
        } else {
            ++state->second;
            head.etag = "\"extra\"";
            for (const auto& h : headers)
                if (h.first == "If-None-Match" && h.second == head.etag) state->validator = true;
            std::string mirror = pkgi_line(0);
            mirror.replace(mirror.find("127.0.0.1"), 9, "mirror.test");
            body = mirror + pkgi_line(1) + pkgi_line(2);
            if (state->refresh) body += pkgi_line(3);
        }
    });
    const auto path = lib::join_path(data, "config.json");
    CHECK(lib::write_file_atomic(path, R"({"PREFERENCES":{"CONTENT_URLS":{"emulators":"http://multiple.test/a"}}})"));
    store::Catalog original;
    original.load();
    CHECK(original.items(category).size() == 2 && state->first == 1);
    original.config().set_sources(category, {{a}, {b}, {a}});
    original.save_config();
    std::string saved;
    CHECK(lib::read_file(path, saved));
    CHECK(lib::Json::parse(saved)["PREFERENCES"]["CONTENT_URLS"]["emulators"].str() == a);
    store::Catalog merged;
    merged.load();
    CHECK(merged.items(category).size() == 3 && state->first == 1 && state->second == 1);
    if (!merged.items(category).empty()) CHECK(merged.items(category)[0].url.find("mirror") == std::string::npos);
    state->refresh = true;
    store::Catalog refreshed;
    refreshed.load(true);
    CHECK(refreshed.items(category).size() == 4 && refreshed.refresh_changed());
    CHECK(state->validator && state->first == 2 && state->second == 2);
    CHECK(!refreshed.problems().empty());
    refreshed.config().set_sources(category, {{a}, {b, false}});
    refreshed.save_config();
    store::Catalog disabled;
    disabled.load();
    CHECK(disabled.items(category).size() == 2);
    disabled.config().set_sources(category, {{a, false}, {b}});
    disabled.save_config();
    store::Catalog secondary;
    secondary.load();
    CHECK(secondary.items(category).size() == 4);
    secondary.config().set_sources(category, {{b}});
    secondary.save_config();
    store::Catalog promoted;
    promoted.load();
    CHECK(promoted.items(category).size() == 4 && state->second == 2 && state->first == 2);
}

TEST(local_emulator_files_combine_seven_and_nine_column_lists) {
    const auto data = lib::join_path(test::temp_dir(), "local-emu");
    const auto folder = lib::join_path(data, "ContentJSONs/emulators");
    lib::make_dirs(folder);
    RestoreServices restore;
    pal::Services services = platform::services();
    ListStorage storage(*services.storage, data);
    services.storage = &storage;
    pal::install(services);
    std::string rows;
    for (int i = 0; i < 43; ++i) {
        const auto n = std::to_string(10000 + i);
        rows += "EMUL" + n + "\tUS\tEmulator " + n + "\thttp://emu.test/" + n + ".pkg\t\t\t" + n + "\n";
    }
    CHECK(lib::write_file_atomic(lib::join_path(folder, "a.tsv"), rows));
    CHECK(lib::write_file_atomic(lib::join_path(folder, "b.TSV"),
        "EMUL10000\tUS\tSame\thttp://emu.test/10000.pkg\t\t\t2026-01-01\t\t10000\n"
        "EMUL10000\tEU\tEU\thttp://emu.test/eu.pkg\t\t\t2026-01-01\t\t56789\n"));
    CHECK(lib::write_file_atomic(lib::join_path(folder, "broken.json"), "broken"));
    CHECK(lib::write_file_atomic(lib::join_path(folder, "ignored.bak"), pkgi_line(0)));
    store::Catalog cat;
    cat.load();
    const auto& items = cat.items(store::Category::Emulators);
    CHECK(items.size() == 44);
    CHECK(!cat.problems().empty());
    if (items.size() != 44) return;
    for (size_t i = 0; i < 43; ++i) CHECK(items[i].size == 10000 + i && items[i].size_exact);
    CHECK(items.back().size == 56789 && items.back().region == "EUR");
}

TEST(homebrew_sources_preserve_distinct_versions_regions_and_apps) {
    const auto data = lib::join_path(test::temp_dir(), "homebrew-sources");
    const auto folder = lib::join_path(data, "ContentJSONs/homebrew");
    lib::make_dirs(folder);
    RestoreServices restore;
    pal::Services services = platform::services();
    ListStorage storage(*services.storage, data);
    services.storage = &storage;
    pal::install(services);
    const auto category = store::Category::Homebrew;
    CHECK(lib::write_file_atomic(lib::join_path(data, "config.json"),
        R"({"PREFERENCES":{"CONTENT_URLS":{"homebrew":["https://brew.test/broken","https://brew.test/good"]}}})"));
    lib::http_register_local_request("https://brew.test", [](const std::string& url, const lib::RequestHeaders&,
                                                            lib::HttpRawResult& head, std::string& body) {
        head.status = 200;
        if (url == "https://brew.test/broken") body = "{";
        else body = R"({"DATA":{"https://brew.test/a.pkg":{"title_id":"EMU000001","name":"Emu","size":50,"region":"US","content_id":"UP0001-EMU000001_00-0000000000000001","app_ver":"01.00"}}})";
    });
    CHECK(lib::write_file_atomic(lib::join_path(folder, "ports.json"), R"({"DATA":{
        "https://brew.test/mirror.pkg":{"title_id":"EMU000001","name":"Mirror","size":50,"region":"US","content_id":"UP0001-EMU000001_00-0000000000000001","app_ver":"01.00"},
        "https://brew.test/v2.pkg":{"title_id":"EMU000001","name":"Emu","size":50,"region":"US","content_id":"UP0001-EMU000001_00-0000000000000001","app_ver":"02.00"},
        "https://brew.test/eu.pkg":{"title_id":"EMU000001","name":"Emu","size":50,"region":"EU","content_id":"UP0001-EMU000001_00-0000000000000001","app_ver":"01.00"},
        "https://brew.test/b.pkg":{"title_id":"EMU000002","name":"Emu","size":50,"region":"US","app_ver":"01.00"}
    }})"));
    store::Catalog cat;
    cat.load();
    CHECK(!cat.problems().empty());
    const auto& items = cat.items(category);
    CHECK(items.size() == 4);
    if (items.size() != 4) return;
    CHECK(items[0].url == "https://brew.test/a.pkg");
    CHECK(items[1].details().package_version == "02.00");
    CHECK(items[2].region == "EUR");
    CHECK(items[3].title_id == "EMU000002");
}
