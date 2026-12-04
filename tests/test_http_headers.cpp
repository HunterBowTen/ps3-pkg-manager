#include <stdio.h>

#include <map>
#include <memory>
#include <mutex>

#include "core/fs.h"
#include "core/json.h"
#include "core/text.h"
#include "net/http.h"
#include "store/catalog.h"
#include "content/ps3/ps3_license.h"
#include "test.h"

namespace {

lib::Json prefs_of(const std::string& text) {
    bool ok = false;
    lib::Json j = lib::Json::parse(text, &ok);
    CHECK(ok);
    return j;
}

std::string header(const std::vector<std::pair<std::string, std::string>>& headers, const std::string& name) {
    for (const auto& h : headers)
        if (lib::iequals(h.first, name)) return h.second;
    return "<none>";
}

bool mentions(const std::vector<std::string>& problems, const std::string& part) {
    for (const auto& p : problems)
        if (p.find(part) != std::string::npos) return true;
    return false;
}

}

TEST(http_headers_global_and_by_host) {
    using namespace store;
    std::vector<std::string> problems;
    Config config;
    config.http_headers = parse_http_headers(prefs_of(R"({
        "HTTP_HEADERS": { "User-Agent": "PKGManager", "X-Token": "all" },
        "HTTP_HEADERS_BY_HOST": {
            "MyServer.COM": { "Cookie": "session=abc123", "X-Token": "mine" },
            "other.host:8080": { "Authorization": "Bearer xyz" },
            "https://third.example/lists/": { "X-Third": "3" }
        }
    })"), &problems);
    CHECK(problems.empty());
    CHECK(config.http_headers.size() == 6);

    auto h = request_headers(config, "http://elsewhere.net/a.pkg");
    CHECK(h.size() == 2);
    CHECK(header(h, "User-Agent") == "PKGManager");
    CHECK(header(h, "X-Token") == "all");
    CHECK(header(h, "Cookie") == "<none>");

    h = request_headers(config, "https://myserver.com/list.json");
    CHECK(h.size() == 3);
    CHECK(header(h, "Cookie") == "session=abc123");
    CHECK(header(h, "X-Token") == "mine");
    h = request_headers(config, "http://MYSERVER.com:8000/x.pkg");
    CHECK(header(h, "Cookie") == "session=abc123");
    CHECK(request_headers(config, "http://sub.myserver.com/x")[0].first != "Cookie");
    CHECK(header(request_headers(config, "http://sub.myserver.com/x"), "Cookie") == "<none>");

    CHECK(header(request_headers(config, "http://other.host:8080/f.pkg"), "Authorization") == "Bearer xyz");
    CHECK(header(request_headers(config, "http://other.host/f.pkg"), "Authorization") == "<none>");
    CHECK(header(request_headers(config, "https://third.example/x"), "X-Third") == "3");

    CHECK(request_headers(config, "not a url").empty());
    CHECK(request_headers(Config{}, "https://myserver.com/list.json").empty());
}

TEST(http_headers_invalid_entries_are_skipped) {
    using namespace store;
    std::vector<std::string> problems;
    const auto headers = parse_http_headers(prefs_of(R"({
        "HTTP_HEADERS": {
            "Good": "yes",
            "Bad Name": "x",
            "": "x",
            "Range": "bytes=0-",
            "host": "evil",
            "Number": 5,
            "Empty": "  ",
            "Split": "a\r\nInjected: 1"
        },
        "HTTP_HEADERS_BY_HOST": {
            "ok.host": { "Cookie": "c=1" },
            "": { "Cookie": "c=2" },
            "not-an-object.host": "Cookie: c=3"
        }
    })"), &problems);
    CHECK(headers.size() == 2);
    CHECK(headers[0].host.empty() && headers[0].name == "Good" && headers[0].value == "yes");
    CHECK(headers[1].host == "ok.host" && headers[1].name == "Cookie" && headers[1].value == "c=1");
    CHECK(problems.size() == 9);
    CHECK(mentions(problems, "\"Bad Name\" skipped: not a valid header name"));
    CHECK(mentions(problems, "\"Range\" skipped: PKG Manager sets this header itself"));
    CHECK(mentions(problems, "\"host\" skipped: PKG Manager sets this header itself"));
    CHECK(mentions(problems, "\"Number\" skipped: its value must be text"));
    CHECK(mentions(problems, "\"Empty\" skipped: no value"));
    CHECK(mentions(problems, "\"Split\" skipped: the value holds a line break"));
    CHECK(mentions(problems, "HTTP_HEADERS_BY_HOST \"\" skipped: not a host name"));
    CHECK(mentions(problems, "\"not-an-object.host\" skipped: not an object of headers"));
    CHECK(!mentions(problems, "c=3") && !mentions(problems, "evil"));

    problems.clear();
    CHECK(parse_http_headers(prefs_of(R"({ "HTTP_HEADERS": ["Cookie: x"], "HTTP_HEADERS_BY_HOST": 1 })"), &problems).empty());
    CHECK(problems.size() == 2 && mentions(problems, "PREFERENCES.HTTP_HEADERS is not an object"));
    problems.clear();
    CHECK(parse_http_headers(prefs_of("{}"), &problems).empty() && problems.empty());
    CHECK(parse_http_headers(lib::Json(), nullptr).empty());
}

TEST(http_headers_sent_with_rap_link) {
    using namespace store;
    const std::shared_ptr<Catalog> before = catalog();
    auto c = std::make_shared<Catalog>();
    std::vector<std::string> problems;
    c->config().http_headers = parse_http_headers(prefs_of(R"({
        "HTTP_HEADERS": { "X-All": "1" },
        "HTTP_HEADERS_BY_HOST": { "raps.test": { "Cookie": "session=rap" } }
    })"), &problems);
    set_catalog(c);
    lib::RequestHeaders seen;
    lib::http_register_local_request("http://raps.test", [&](const std::string&, const lib::RequestHeaders& headers,
                                                             lib::HttpRawResult& head, std::string& body) {
        seen = headers;
        head.status = 200;
        head.content_type = "text/plain";
        body = "0123456789abcdef0123456789abcdef";
    });
    Item item;
    item.title_id = "NPUB31842";
    item.content_id = "UP4040-NPUB31842_00-99VIDAS000000000";
    item.rap = "MISSING";
    item.edit_details().rap_url = "http://raps.test/UP4040-NPUB31842_00-99VIDAS000000000.rap";
    const license::Recovery r = license::recover_at(item, {}, test::temp_dir() + "/no-home");
    CHECK(r.found);
    CHECK(header(seen, "Cookie") == "session=rap");
    CHECK(header(seen, "X-All") == "1");
    set_catalog(before);
}

namespace {

const char* kRedirectConfig = R"({
    "HTTP_HEADERS": { "User-Agent": "PKGManager-test", "X-Plain": "p", "X-Api-Token": "global-secret" },
    "HTTP_HEADERS_BY_HOST": {
        "a.test": { "Cookie": "session=a", "X-Mine": "a-only" },
        "b.test": { "X-B": "b-only" }
    }
})";

std::vector<lib::ScopedHeader> redirect_headers() {
    std::vector<std::string> problems;
    auto h = store::parse_http_headers(prefs_of(kRedirectConfig), &problems);
    CHECK(problems.empty());
    return h;
}

struct Seen {
    std::mutex lock;
    std::vector<std::pair<std::string, lib::RequestHeaders>> requests;
    void add(const std::string& url, const lib::RequestHeaders& headers) {
        std::lock_guard<std::mutex> l(lock);
        requests.push_back({url, headers});
    }
};

void serve_redirects(const std::string& origin, Seen& seen, std::map<std::string, std::string> routes) {
    lib::http_register_local_request(origin, [&seen, origin, routes](const std::string& url, const lib::RequestHeaders& headers,
                                                                     lib::HttpRawResult& head, std::string& body) {
        seen.add(url, headers);
        const std::string path = url.substr(origin.size());
        auto to = routes.find(path);
        if (to != routes.end()) {
            head.status = 302;
            head.location = to->second;
            return;
        }
        head.status = 200;
        head.content_type = "text/plain";
        body = "ok";
    });
}

lib::RequestHeaders last_headers(Seen& seen, const std::string& url) {
    lib::RequestHeaders found;
    bool any = false;
    for (const auto& r : seen.requests)
        if (r.first == url) { found = r.second; any = true; }
    CHECK(any);
    return found;
}

}

TEST(http_headers_rules_per_hop) {
    const auto all = redirect_headers();
    auto h = lib::headers_for_hop(all, "http://a.test/x", "http://a.test/x");
    CHECK(header(h, "Cookie") == "session=a" && header(h, "X-Mine") == "a-only");
    CHECK(header(h, "X-Api-Token") == "global-secret" && header(h, "X-Plain") == "p");
    h = lib::headers_for_hop(all, "http://a.test/x", "http://b.test/y");
    CHECK(header(h, "Cookie") == "<none>" && header(h, "X-Mine") == "<none>");
    CHECK(header(h, "X-Api-Token") == "<none>");
    CHECK(header(h, "X-B") == "b-only" && header(h, "X-Plain") == "p" && header(h, "User-Agent") == "PKGManager-test");
    h = lib::headers_for_hop(all, "https://a.test/x", "http://a.test/x");
    CHECK(header(h, "Cookie") == "<none>" && header(h, "X-Mine") == "<none>" && header(h, "X-Api-Token") == "<none>");
    CHECK(header(h, "User-Agent") == "PKGManager-test" && header(h, "X-Plain") == "p");
    h = lib::headers_for_hop(all, "http://a.test/x", "https://A.test:8443/x");
    CHECK(header(h, "Cookie") == "session=a" && header(h, "X-Api-Token") == "global-secret");

    CHECK(lib::credential_header("Cookie") && lib::credential_header("authorization"));
    CHECK(lib::credential_header("Proxy-Authorization") && lib::credential_header("X-Auth-User"));
    CHECK(lib::credential_header("X-API-KEY") && lib::credential_header("X-Client-Secret"));
    CHECK(!lib::credential_header("User-Agent") && !lib::credential_header("Accept-Language"));
}

TEST(http_headers_follow_redirects_safely) {
    const auto all = redirect_headers();
    Seen a, b, sa;
    serve_redirects("http://a.test", a,
                    {{"/same", "/final"}, {"/cross", "http://b.test/final"}, {"/round", "http://b.test/back"}});
    serve_redirects("http://b.test", b, {{"/back", "http://a.test/returned"}});
    serve_redirects("https://a.test", sa, {{"/down", "http://a.test/downgraded"}});
    const auto fetch = [&](const std::string& url) {
        lib::HttpRequest request;
        request.url = url;
        request.scoped_headers = all;
        const auto r = lib::http_request(request);
        CHECK(r.ok() && r.body == "ok");
        return r;
    };

    fetch("http://a.test/same");
    auto h = last_headers(a, "http://a.test/final");
    CHECK(header(h, "Cookie") == "session=a" && header(h, "X-Mine") == "a-only" && header(h, "X-Api-Token") == "global-secret");
    CHECK(header(h, "User-Agent") == "PKGManager-test");

    fetch("http://a.test/cross");
    h = last_headers(b, "http://b.test/final");
    CHECK(header(h, "Cookie") == "<none>" && header(h, "X-Mine") == "<none>" && header(h, "X-Api-Token") == "<none>");
    CHECK(header(h, "User-Agent") == "PKGManager-test" && header(h, "X-Plain") == "p" && header(h, "X-B") == "b-only");

    fetch("https://a.test/down");
    h = last_headers(a, "http://a.test/downgraded");
    CHECK(header(h, "Cookie") == "<none>" && header(h, "X-Api-Token") == "<none>");
    CHECK(header(h, "User-Agent") == "PKGManager-test");

    const auto r = fetch("http://a.test/round");
    CHECK(r.final_url == "http://a.test/returned");
    h = last_headers(b, "http://b.test/back");
    CHECK(header(h, "Cookie") == "<none>" && header(h, "X-Api-Token") == "<none>");
    h = last_headers(a, "http://a.test/returned");
    CHECK(header(h, "Cookie") == "session=a" && header(h, "X-Api-Token") == "global-secret");

    lib::HttpRequest once;
    once.url = "http://a.test/cross";
    once.scoped_headers = all;
    once.follow_redirects = false;
    CHECK(lib::http_request(once).status == 302);
}

TEST(http_headers_parallel_download_after_redirect) {
    const auto all = redirect_headers();
    Seen a, cdn;
    serve_redirects("http://a.test", a, {{"/big.pkg", "http://cdn.test/big.pkg"}});
    std::string file;
    for (int i = 0; i < 4096; ++i) file.push_back((char)('a' + i % 26));
    lib::http_register_local_request("http://cdn.test", [&cdn, file](const std::string& url, const lib::RequestHeaders& headers,
                                                                     lib::HttpRawResult& head, std::string& body) {
        cdn.add(url, headers);
        unsigned long long from = 0, to = 0;
        const std::string range = header(headers, "Range");
        if (sscanf(range.c_str(), "bytes=%llu-%llu", &from, &to) == 2 && to < file.size() && from <= to) {
            head.status = 206;
            head.content_range = "bytes " + std::to_string(from) + "-" + std::to_string(to) + "/" + std::to_string(file.size());
            body = file.substr(from, to - from + 1);
        } else {
            head.status = 200;
            body = file;
        }
        head.content_type = "application/octet-stream";
    });
    lib::http_set_parallel_chunk(1024);
    lib::HttpRequest request;
    request.url = "http://a.test/big.pkg";
    request.scoped_headers = all;
    const std::string path = test::temp_dir() + "/redirected.pkg";
    const auto r = lib::http_download_parallel(request, path, nullptr, 3);
    lib::http_set_parallel_chunk(64ull << 20);
    CHECK(r.ok());
    std::string saved;
    CHECK(lib::read_file(path, saved, 1 << 20) && saved == file);

    CHECK(a.requests.size() == 1);
    CHECK(header(a.requests[0].second, "Cookie") == "session=a");
    CHECK(cdn.requests.size() >= 5);
    for (const auto& req : cdn.requests) {
        CHECK(header(req.second, "Cookie") == "<none>");
        CHECK(header(req.second, "X-Mine") == "<none>");
        CHECK(header(req.second, "X-Api-Token") == "<none>");
        CHECK(header(req.second, "User-Agent") == "PKGManager-test");
    }
}
