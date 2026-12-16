#include "store/catalog.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <algorithm>
#include <iterator>
#include <map>
#include <string>
#include <vector>

#include "core/fs.h"
#include "core/i18n.h"
#include "core/log.h"
#include "core/sha256.h"
#include "core/text.h"
#include "net/client.h"
#include "net/http.h"
#include "net/url.h"
#include "pal/services.h"
#include "store/catalog_detail.h"
#include "store/github.h"
#include "store/metadata.h"

namespace store {

using detail::kCategories;
using detail::kConfigSpelling;
using detail::proper_url;

namespace {

struct ListVersion {
    std::string etag, last_modified;
    bool any() const { return !etag.empty() || !last_modified.empty(); }
};

std::string list_version_path(const std::string& web_copy) {
    return web_copy.substr(0, web_copy.size() - 5) + ".meta";
}

ListVersion read_list_version(const std::string& web_copy) {
    std::string text;
    ListVersion v;
    if (!lib::read_file(list_version_path(web_copy), text, 4096)) return v;
    bool ok = false;
    const lib::Json j = lib::Json::parse(text, &ok);
    if (!ok || !j.is_object()) return v;
    v.etag = j["etag"].str();
    v.last_modified = j["last_modified"].str();
    for (std::string* s : {&v.etag, &v.last_modified})
        for (unsigned char ch : *s)
            if (ch < 0x20 || ch == 0x7F) {
                s->clear();
                break;
            }
    return v;
}

void write_list_version(const std::string& web_copy, const lib::HttpResponse& response) {
    const std::string path = list_version_path(web_copy);
    if (response.etag.empty() && response.last_modified.empty()) {
        lib::remove_file(path);
        return;
    }
    lib::Json j = lib::Json::object();
    j.set("etag", response.etag);
    j.set("last_modified", response.last_modified);
    lib::write_file_atomic(path, j.dump());
}

std::string file_digest(const std::string& path) {
    FILE* file = lib::open_file(path, "rb");
    if (!file) return std::string();
    lib::Sha256 h;
    std::vector<char> chunk(64 * 1024);
    size_t got = 0;
    while ((got = fread(chunk.data(), 1, chunk.size(), file)) > 0) h.update(chunk.data(), got);
    fclose(file);
    return h.hex();
}

std::string etag_value(const std::string& etag) {
    return lib::starts_with(etag, "W/") ? etag.substr(2) : etag;
}

}

bool Catalog::lists_changed(const Config& config, const std::string& data_root) {
    const std::string dir = lib::join_path(data_root, "ContentJSONs");
    for (int i = 0; i < (int)Category::Count; ++i) {
        const Category c = (Category)i;
        const std::string& url = config.content_urls[i];
        if (url.empty()) continue;
        const std::string file = lib::join_path(dir, category_file(c));
        const std::string web_copy = file.substr(0, file.size() - 5) + ".web.json";
        std::string saved_url;
        if (!lib::file_exists(web_copy) || !lib::read_file(web_copy.substr(0, web_copy.size() - 5) + ".url", saved_url) ||
            lib::trim(saved_url) != url) {
            LOG("catalog: check: %s list never saved", category_name(c));
            return true;
        }
        const ListVersion saved = read_list_version(web_copy);
        lib::HttpRequest request = lib::make_request(lib::Fetch::ListCheck, url);
        request.method = "HEAD";
        request.scoped_headers = config.http_headers;
        const lib::HttpResponse head = lib::http_request(request);
        if (!head.ok()) {
            LOG("catalog: check: %s list not reached (%s)", category_name(c), lib::describe_failure(head).c_str());
            continue;
        }
        const bool same = !head.etag.empty() && !saved.etag.empty()
                              ? etag_value(head.etag) == etag_value(saved.etag)
                              : !head.last_modified.empty() && head.last_modified == saved.last_modified;
        if (!same) {
            LOG("catalog: check: %s list changed (or its server gives no version)", category_name(c));
            return true;
        }
    }
    return false;
}

void Catalog::load_category(Category c) {
    const std::string dir = lib::join_path(pal::storage().data_root(), "ContentJSONs");
    const std::string file = lib::join_path(dir, category_file(c));
    const std::string web_copy = file.substr(0, file.size() - 5) + ".web.json";
    std::string text, problem;
    const std::string& url = config_.content_urls[(int)c];
    bool from_web = false;
    bool have_fetched = false;
    std::vector<Item> fetched;
    std::string fetched_problem;
    size_t fetched_bytes = 0;
    const std::string url_file = web_copy.substr(0, web_copy.size() - 5) + ".url";
    if (list_room_bytes_ == 0 && (!url.empty() || lib::file_exists(file))) {
        titles_left_out_ = true;
        problems_.push_back(std::string(category_name(c)) + ": left out, not enough memory");
        if (refresh_)
            refresh_notes_.push_back(lib::Tf("{1}: not refreshed ({2})", {lib::Tf("{1} list", {lib::T(category_name(c))}),
                                                                         lib::T("not enough memory")}));
        LOG("catalog: %s: left out, the catalog budget is used up", category_name(c));
        return;
    }
    ListRoom room;
    room.bytes = list_room_bytes_;
    std::string saved, saved_url;
    const uint64_t saved_size = lib::file_size(web_copy);
    const bool have_copy = saved_size > 0 && saved_size <= kMaxListBytes && lib::read_file(url_file, saved_url, 4096) &&
                           lib::trim(saved_url) == url;
    const auto read_saved = [&web_copy]() {
        std::string copy;
        lib::read_file(web_copy, copy, kMaxListBytes);
        return copy;
    };
    if (!url.empty() && have_copy && !refresh_) {
        text = read_saved();
        from_web = true;
    } else if (!url.empty()) {
        lib::HttpRequest request = lib::make_request(lib::Fetch::List, url);
        request.scoped_headers = config_.http_headers;
        const ListVersion version = have_copy ? read_list_version(web_copy) : ListVersion{};
        if (!version.etag.empty()) request.headers.emplace_back("If-None-Match", version.etag);
        if (!version.last_modified.empty()) request.headers.emplace_back("If-Modified-Since", version.last_modified);
        lib::HttpResponse response = lib::http_request(request);
        const std::string list = lib::Tf("{1} list", {lib::T(category_name(c))});
        if (response.status == 304 && have_copy) {
            text = read_saved();
            from_web = true;
            refresh_notes_.push_back(lib::Tf("{1}: unchanged", {list}));
        } else if (response.ok() && !parse_content(response.body, c, fetched, fetched_problem, &room)) {
            problems_.push_back(url + ": " + fetched_problem);
            if (refresh_) refresh_notes_.push_back(lib::Tf("{1}: not refreshed ({2})", {list, lib::T(fetched_problem)}));
            fetched.clear();
            room.used = 0;
            room.left_out = 0;
            if (have_copy) {
                text = read_saved();
                from_web = true;
            }
        } else if (response.ok()) {
            text = std::move(response.body);
            from_web = true;
            have_fetched = true;
            fetched_bytes = text.size();
            auto digest = [](const std::string& body) {
                lib::Sha256 h;
                h.update(body.data(), body.size());
                return h.hex();
            };
            if (have_copy && file_digest(web_copy) == digest(text)) {
                refresh_notes_.push_back(lib::Tf("{1}: unchanged", {list}));
                write_list_version(web_copy, response);
            } else {
                if (have_copy) saved = read_saved();
                lib::write_file_atomic(web_copy, text);
                lib::write_file_atomic(url_file, url);
                write_list_version(web_copy, response);
                std::string().swap(text);
                if (have_copy) {
                    std::vector<Item> before;
                    std::string ignored;
                    ListRoom before_room;
                    before_room.bytes = list_room_bytes_;
                    parse_content(saved, c, before, ignored, &before_room);
                    std::string().swap(saved);
                    const ListDiff d = diff_lists(before, fetched);
                    refresh_notes_.push_back(lib::Tf("{1}: {2} new, {3} changed, {4} removed",
                                                    {list, std::to_string(d.added), std::to_string(d.changed),
                                                     std::to_string(d.removed)}));
                    refresh_changes_.push_back(refresh_notes_.back());
                } else if (refresh_) {
                    refresh_notes_.push_back(lib::Tf("{1}: downloaded", {list}));
                    refresh_changes_.push_back(refresh_notes_.back());
                }
            }
            std::string().swap(saved);
            std::string().swap(text);
        } else {
            problems_.push_back(std::string(category_name(c)) + ": " + lib::describe_failure(response));
            if (refresh_) refresh_notes_.push_back(lib::Tf("{1}: not refreshed ({2})", {list, lib::describe_failure(response)}));
            if (have_copy) text = read_saved();
        }
    }
    std::string source = from_web ? url : std::string(category_file(c));
    if (!have_fetched && text.empty() && !lib::read_file(file, text, kMaxListBytes)) {
        if (lib::file_size(file) > kMaxListBytes)
            problems_.push_back(std::string(category_file(c)) + ": larger than 16 MB, not read");
        const char* pkgi = category_pkgi_file(c);
        if (pkgi && lib::read_file(lib::join_path(dir, pkgi), text, kMaxListBytes)) {
            source = pkgi;
        }
        else {
            return;
        }
    }
    std::vector<Item>& out = items_[(int)c];
    const uint64_t parse_started = pal::clock().now_ms();
    if (have_fetched && out.empty()) {
        out.swap(fetched);
        problem = fetched_problem;
    } else if (have_fetched) {
        out.insert(out.end(), std::make_move_iterator(fetched.begin()), std::make_move_iterator(fetched.end()));
        problem = fetched_problem;
    } else if (!parse_content(text, c, out, problem, &room)) {
        problems_.push_back(source + ": " + problem);
        return;
    }
    if (room.left_out) {
        titles_left_out_ = true;
        problems_.push_back(std::string(category_name(c)) + ": " + std::to_string(room.left_out) +
                            " titles left out, not enough memory");
        LOG("catalog: %s: %zu titles left out, the catalog budget is used up", category_name(c), room.left_out);
    }
    if (!problem.empty()) LOG("catalog: %s: %s", source.c_str(), problem.c_str());
    LOG("catalog: %s: %zu titles%s (%zu KB, read in %llu ms; %s)", category_name(c), out.size(),
        from_web ? " from the web" : "", (have_fetched ? fetched_bytes : text.size()) / 1024,
        (unsigned long long)(pal::clock().now_ms() - parse_started), pal::system().memory_report().c_str());
}

void Catalog::resolve_latest_releases() {
    const std::string cache_path = lib::join_path(pal::storage().data_root(), "PKGMANAGER-releases.json");
    std::string cache_text;
    lib::read_file(cache_path, cache_text, 1024 * 1024);
    bool ok = false;
    lib::Json cache = lib::Json::parse(cache_text, &ok);
    if (!ok || !cache.is_object()) cache = lib::Json::object();

    std::vector<std::string> repos;
    for (const auto& cat : items_)
        for (const auto& it : cat)
            if (!it.details().github_repo.empty() &&
                std::find(repos.begin(), repos.end(), it.details().github_repo) == repos.end())
                repos.push_back(it.details().github_repo);

    const int64_t now = (int64_t)time(nullptr);
    const int64_t kTtl = 6 * 3600;
    for (const std::string& repo : repos) {
        const int64_t checked = (int64_t)cache[repo]["checked"].integer(0);
        if (now > 0 && checked > 0 && now - checked < kTtl && cache[repo].has("published_at")) continue;
        const github::Answer answer = github::latest_release(repo);
        if (answer.outcome == github::Outcome::Found) {
            const github::Release& rel = answer.release;
            lib::Json entry = lib::Json::object();
            entry.set("version", rel.version);
            entry.set("published_at", rel.published_at);
            lib::Json sizes = lib::Json::object();
            lib::Json urls = lib::Json::object();
            for (const auto& a : rel.assets) {
                sizes.set(a.name, (double)a.size);
                urls.set(a.name, a.download_url);
            }
            entry.set("assets", sizes);
            entry.set("urls", urls);
            entry.set("checked", (double)now);
            cache.set(repo, entry);
        } else if (answer.outcome == github::Outcome::Limited) {
            LOG("catalog: GitHub rate limit reached; %s and the rest keep their cached releases", repo.c_str());
            break;
        } else {
            LOG("catalog: latest release for %s: %s", repo.c_str(), lib::describe_failure(answer.response).c_str());
        }
    }
    lib::write_file_atomic(cache_path, cache.dump(true));

    for (auto& cat : items_)
        for (auto& it : cat) {
            if (it.details().github_repo.empty()) continue;
            ItemDetails& d = it.edit_details();
            const lib::Json& entry = cache[d.github_repo];
            if (it.category == Category::Homebrew)
                d.latest_release_date = game_date(entry["published_at"].str().substr(0, 10));
            if (it.url.find("/releases/latest/download/") == std::string::npos) continue;
            const std::string url = entry["urls"][d.github_asset].str();
            if (url.empty()) continue;
            it.url = proper_url(url);
            d.sha256.clear();
            const std::string v = entry["version"].str();
            if (!v.empty()) it.version = v;
            const uint64_t size = (uint64_t)entry["assets"][d.github_asset].integer(0);
            if (size > 0) it.size = size;
        }
}

void Catalog::mark_shared_title_ids() {
    std::map<std::string, int> uses;
    for (Category c : {Category::Homebrew, Category::Emulators})
        for (const Item& it : items_[(int)c])
            if (!it.title_id.empty()) ++uses[it.title_id];
    size_t shared = 0;
    for (Category c : {Category::Homebrew, Category::Emulators})
        for (Item& it : items_[(int)c]) {
            const auto found = uses.find(it.title_id);
            if (found == uses.end() || found->second < 2) continue;
            it.edit_details().shared_title_id = true;
            ++shared;
        }
    if (shared) LOG("catalog: %zu homebrew titles share a title ID with another", shared);
}

}
