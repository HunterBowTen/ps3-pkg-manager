#include <atomic>
#include <string>

#include "net/client.h"
#include "net/http.h"
#include "net/retry.h"
#include "net/url.h"
#include "store/github.h"
#include "store/updater.h"
#include "test.h"

namespace {

void serve_flaky(const std::string& origin, std::atomic<int>& calls, int failures, int status,
                 const std::string& retry_after = "") {
    lib::http_register_local_request(origin, [&calls, failures, status, retry_after](
                                                 const std::string&, const lib::RequestHeaders&,
                                                 lib::HttpRawResult& head, std::string& body) {
        const int n = ++calls;
        if (n <= failures) {
            head.status = status;
            head.retry_after = retry_after;
            body = "busy";
            return;
        }
        head.status = 200;
        head.content_type = "text/plain";
        body = "ok";
    });
}

lib::RetryPolicy quick(int attempts) {
    lib::RetryPolicy p;
    p.attempts = attempts;
    p.base_ms = 1;
    p.cap_ms = 4;
    p.max_retry_after_s = 5;
    return p;
}

}

TEST(retry_only_transient_statuses) {
    for (int s : {-1, 408, 425, 429, 500, 502, 503, 504}) CHECK(lib::retryable_status(s));
    for (int s : {200, 206, 304, 400, 401, 403, 404, 410, 501}) CHECK(!lib::retryable_status(s));
}

TEST(retry_backoff_is_full_jitter_under_a_cap) {
    lib::RetryPolicy p;
    p.base_ms = 100;
    p.cap_ms = 1000;
    const int ceilings[] = {100, 200, 400, 800, 1000, 1000};
    for (int i = 0; i < 6; ++i) {
        const int next = i + 2;
        CHECK(lib::backoff_ms(p, next, 0) == 0);
        CHECK(lib::backoff_ms(p, next, (uint64_t)ceilings[i]) == ceilings[i]);
        for (uint64_t r : {7ull, 12345ull, 0xFFFFFFFFFFFFull}) {
            const int ms = lib::backoff_ms(p, next, r);
            CHECK(ms >= 0 && ms <= ceilings[i]);
        }
    }
    CHECK(lib::backoff_ms(p, 200, ~0ull) <= 1000);
}

TEST(retry_after_reads_seconds_and_http_dates) {
    CHECK(lib::retry_after_seconds("120", 0) == 120);
    CHECK(lib::retry_after_seconds(" 3 ", 0) == 3);
    CHECK(lib::retry_after_seconds("", 0) == -1);
    CHECK(lib::retry_after_seconds("soon", 0) == -1);
    CHECK(lib::retry_after_seconds("-5", 0) == -1);
    const char* date = "Wed, 21 Oct 2015 07:28:00 GMT";
    CHECK(lib::retry_after_seconds(date, 1445412480 - 90) == 90);
    CHECK(lib::retry_after_seconds(date, 1445412480 + 10) == 0);
    CHECK(lib::retry_after_seconds("Wed, 21 Foo 2015 07:28:00 GMT", 0) == -1);
}

TEST(retry_wait_follows_the_policy) {
    lib::RetryPolicy p;
    p.attempts = 3;
    p.base_ms = 100;
    p.cap_ms = 1000;
    p.max_retry_after_s = 30;
    lib::HttpResponse r;
    r.status = 503;
    CHECK(lib::retry_wait_ms(p, "GET", r, 2, 0, 50) == 50);
    CHECK(lib::retry_wait_ms(p, "HEAD", r, 3, 0, 50) == 50);
    CHECK(lib::retry_wait_ms(p, "GET", r, 4, 0, 50) == -1);
    CHECK(lib::retry_wait_ms(p, "POST", r, 2, 0, 50) == -1);
    r.retry_after = "2";
    CHECK(lib::retry_wait_ms(p, "GET", r, 2, 0, 50) == 2000);
    r.retry_after = "120";
    CHECK(lib::retry_wait_ms(p, "GET", r, 2, 0, 50) == -1);
    r.status = 404;
    r.retry_after.clear();
    CHECK(lib::retry_wait_ms(p, "GET", r, 2, 0, 50) == -1);
    r.status = 200;
    CHECK(lib::retry_wait_ms(p, "GET", r, 2, 0, 50) == -1);
}

TEST(http_request_retries_until_an_answer) {
    std::atomic<int> calls{0};
    serve_flaky("http://flaky.test", calls, 2, 503);
    lib::HttpRequest request;
    request.url = "http://flaky.test/list.json";
    request.retry = quick(3);
    const lib::HttpResponse r = lib::http_request(request);
    CHECK(r.ok());
    CHECK(r.body == "ok");
    CHECK(r.attempts == 3);
    CHECK(calls == 3);
}

TEST(http_request_gives_up_after_its_attempts) {
    std::atomic<int> calls{0};
    serve_flaky("http://down.test", calls, 100, 502);
    lib::HttpRequest request;
    request.url = "http://down.test/x";
    request.retry = quick(4);
    const lib::HttpResponse r = lib::http_request(request);
    CHECK(r.status == 502);
    CHECK(r.attempts == 4);
    CHECK(calls == 4);
}

TEST(http_request_does_not_retry_by_default_or_final_answers) {
    std::atomic<int> calls{0};
    serve_flaky("http://once.test", calls, 100, 503);
    lib::HttpRequest request;
    request.url = "http://once.test/x";
    CHECK(lib::http_request(request).status == 503);
    CHECK(calls == 1);

    std::atomic<int> missing{0};
    serve_flaky("http://missing.test", missing, 100, 404);
    request.url = "http://missing.test/x";
    request.retry = quick(5);
    CHECK(lib::http_request(request).status == 404);
    CHECK(missing == 1);

    std::atomic<int> posts{0};
    serve_flaky("http://post.test", posts, 100, 503);
    request.url = "http://post.test/x";
    request.method = "POST";
    CHECK(lib::http_request(request).status == 503);
    CHECK(posts == 1);
}

TEST(http_request_honours_retry_after) {
    std::atomic<int> calls{0};
    serve_flaky("http://limited.test", calls, 1, 429, "0");
    lib::HttpRequest request;
    request.url = "http://limited.test/x";
    request.retry = quick(2);
    const lib::HttpResponse r = lib::http_request(request);
    CHECK(r.ok() && calls == 2);

    std::atomic<int> long_calls{0};
    serve_flaky("http://slow-down.test", long_calls, 100, 429, "3600");
    request.url = "http://slow-down.test/x";
    const lib::HttpResponse refused = lib::http_request(request);
    CHECK(refused.status == 429);
    CHECK(refused.retry_after == "3600");
    CHECK(long_calls == 1);
}

TEST(client_presets_set_timeouts_limits_and_retries) {
    const lib::HttpRequest list = lib::make_request(lib::Fetch::List, "http://lists.test/GAMES.json");
    CHECK(list.url == "http://lists.test/GAMES.json");
    CHECK(list.timeout_seconds == lib::fetch_profile(lib::Fetch::List).timeout_seconds);
    CHECK(list.max_bytes == 16ull * 1024 * 1024);
    CHECK(list.retry.attempts > 1);
    CHECK(lib::make_request(lib::Fetch::Package, "http://x.test/a.pkg").retry.attempts == 1);
    CHECK(lib::make_request(lib::Fetch::Probe, "http://x.test/a.pkg").retry.attempts == 1);

    const lib::HttpRequest range = lib::make_range_request("http://x.test/a.pkg", 100, 50);
    CHECK(range.max_bytes == 50);
    CHECK(range.headers.size() == 1 && range.headers[0].first == "Range" && range.headers[0].second == "bytes=100-149");
    CHECK(std::string(lib::user_agent()).find("PKGManager/") == 0);
}

TEST(is_web_url_takes_http_and_https_only) {
    CHECK(lib::is_web_url("http://example.com/a.pkg"));
    CHECK(lib::is_web_url("https://example.com/"));
    CHECK(lib::is_web_url("HTTPS://EXAMPLE.COM/"));
    CHECK(!lib::is_web_url("http:/example.com"));
    CHECK(!lib::is_web_url("ftp://example.com"));
    CHECK(!lib::is_web_url("/dev_hdd0/packages/a.pkg"));
    CHECK(!lib::is_web_url("art:http://example.com/a.jpg"));
    CHECK(!lib::is_web_url(""));
}

TEST(github_release_is_parsed_once_for_everyone) {
    store::github::Release r;
    CHECK(store::github::parse_release(
        "{\"tag_name\":\"v1.2.3\",\"published_at\":\"2026-11-30T10:00:00Z\",\"prerelease\":false,\"assets\":["
        "{\"name\":\"App.pkg\",\"url\":\"https://api.github.com/repos/o/r/releases/assets/7\","
        "\"browser_download_url\":\"https://github.com/o/r/releases/download/v1.2.3/App.pkg\",\"size\":1234,"
        "\"digest\":\"sha256:abcd\"}]}",
        r));
    CHECK(r.tag == "v1.2.3" && r.version == "1.2.3");
    CHECK(r.published_at == "2026-11-30T10:00:00Z");
    CHECK(r.assets.size() == 1);
    CHECK(r.assets[0].size == 1234 && r.assets[0].sha256 == "abcd");
    CHECK(r.assets[0].api_url.find("/releases/assets/7") != std::string::npos);
    CHECK(!store::github::parse_release("{\"message\":\"Not Found\"}", r));
    CHECK(!store::github::parse_release("not json", r));

    std::string tag, url, sha;
    uint64_t size = 0;
    CHECK(store::updater::parse_release(
        "{\"tag_name\":\"v1.2.3\",\"assets\":[{\"name\":\"notes.txt\"},{\"name\":\"App.pkg\","
        "\"url\":\"https://api.github.com/repos/o/r/releases/assets/7\",\"size\":9,\"digest\":\"sha256:ff\"}]}",
        tag, url, size, sha));
    CHECK(tag == "v1.2.3" && size == 9 && sha == "ff" && url.find("/releases/assets/7") != std::string::npos);
    CHECK(store::updater::newer("v1.0.1", "1.0.0"));
    CHECK(!store::updater::newer("v1.0.0", "1.0.0"));
    CHECK(!store::updater::newer("v0.9.9", "1.0.0"));
}

TEST(release_notes_keep_only_the_changes) {
    const std::string notes =
        "## Homebrew edition\r\n\r\n### Changes\r\n\r\n* **Search:** search is on `Square`.\r\n"
        "* See [the guide](https://example.com/guide) first.\r\n\r\n### Install\r\n\r\n- **PS3:** copy it.\r\n";
    CHECK(store::updater::release_changes(notes) == "- Search: search is on Square.\n- See the guide first.");
    CHECK(store::updater::release_changes("* One\n* Two\n\n### Install\n- Copy") == "- One\n- Two");
    CHECK(store::updater::release_changes("###\n").empty());
    CHECK(store::updater::release_changes("").empty());
}

TEST(cdn_etags_with_a_time_are_matched_by_their_hash) {
    lib::RemoteValidators saved{"\"d29edd10b821f6ff64dc1403a4c848cc:1619065567.123311\"", "Fri, 11 Oct 2013 01:57:45 GMT"};
    lib::RemoteValidators other_edge{"\"d29edd10b821f6ff64dc1403a4c848cc:1700000000.5\"", "Fri, 11 Oct 2013 01:57:45 GMT"};
    lib::RemoteValidators new_file{"\"00000000000000000000000000000000:1619065567.123311\"", "Sat, 12 Oct 2013 01:57:45 GMT"};
    CHECK(lib::compare_validators(saved, other_edge) == lib::RemoteMatch::Same);
    CHECK(lib::compare_validators(saved, new_file) == lib::RemoteMatch::Changed);
    CHECK(saved.if_range() == "Fri, 11 Oct 2013 01:57:45 GMT");
    lib::RemoteValidators plain{"\"abc:def\"", "Fri, 11 Oct 2013 01:57:45 GMT"};
    CHECK(plain.if_range() == "\"abc:def\"");
    CHECK(lib::compare_validators(plain, {"\"abc:xyz\"", ""}) == lib::RemoteMatch::Changed);
    lib::RemoteValidators no_date{"\"d29edd10b821f6ff64dc1403a4c848cc:1619065567.123311\"", ""};
    CHECK(no_date.if_range() == no_date.etag);
}
