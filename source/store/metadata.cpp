#include "store/metadata.h"
#include <stdio.h>

#include <algorithm>
#include <atomic>
#include <map>
#include <mutex>
#include <set>

#include "core/i18n.h"
#include "miniz.h"
#include "core/fs.h"
#include "core/log.h"
#include "core/worker.h"
#include "core/text.h"
#include "net/http.h"
#include "pal/services.h"
#include "store/covers.h"
#include "store/open_media.h"
#include "core/redraw.h"
#include "net/client.h"
#include "net/url.h"
#include "store/endpoints.h"

namespace store {
namespace {
constexpr const char* kApi = endpoints::kPsStoreApi;
constexpr const char* kProductPage = endpoints::kPsStoreProductPage;
constexpr size_t kMaxScreenshots = 12;

struct Storefront { const char* country; const char* language; const char* name; };
constexpr Storefront kUS{"US", "en", N_("USA")}, kGB{"GB", "en", N_("Europe")}, kJP{"JP", "ja", N_("Japan")}, kHK{"HK", "en", N_("Asia")},
    kKR{"KR", "ko", "Korea"};

Storefront storefront_of(const std::string& content_id) {
    if (lib::starts_with(content_id, "EP")) return kGB;
    if (lib::starts_with(content_id, "JP")) return kJP;
    if (lib::starts_with(content_id, "HP")) return kHK;
    if (lib::starts_with(content_id, "KP")) return kKR;
    return kUS;
}

std::vector<Storefront> storefronts(const Item& item) {
    std::vector<Storefront> out;
    if (!item.content_id.empty()) {
        out.push_back(storefront_of(item.content_id));
    } else {
        const std::string region = region_label(item.region);
        out.push_back(region == "EUR" ? kGB : region == "JAP" ? kJP : region == "ASIA" ? kHK : kUS);
    }
    for (const Storefront& s : {kUS, kGB, kJP, kHK, kKR})
        if (s.country != out[0].country) out.push_back(s);
    return out;
}

bool classic(const Item& item) {
    return item.category == Category::PS1 || item.category == Category::PS2 || item.category == Category::PSP;
}

std::string path_of(const Storefront& s) { return std::string(s.country) + "/" + s.language + "/999/"; }

bool content_id_valid(const std::string& id) {
    if (id.size() != 36 || id[6] != '-' || id[16] != '_' || id[19] != '-') return false;
    for (char c : id)
        if (!((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_')) return false;
    return true;
}
bool title_id_valid(const std::string& id) {
    if (id.size() != 9) return false;
    for (int i = 0; i < 9; ++i) {
        const char c = id[i];
        if (i < 4 ? !(c >= 'A' && c <= 'Z') : !(c >= '0' && c <= '9')) return false;
    }
    return true;
}

std::atomic<uint64_t> g_refused_until{0};
constexpr uint64_t kRefusedPauseMs = 10 * 60 * 1000;
const char* const kNoLongerListed = N_("That game is no longer listed on the PlayStation Store.");
const char* const kRefused = N_("The PlayStation Store is refusing requests for now. Try again in a few minutes.");

lib::Json get_json(const std::string& path, std::string& problem, bool* missing = nullptr) {
    if (pal::clock().now_ms() < g_refused_until) { problem = kRefused; return {}; }
    const auto response = lib::http_request(lib::make_request(lib::Fetch::Api, kApi + path));
    if (missing) *missing = response.status == 404;
    if (response.status == 403 || response.status == 429) {
        g_refused_until = pal::clock().now_ms() + kRefusedPauseMs;
        problem = kRefused;
        return {};
    }
    if (!response.ok()) {
        if (response.status != 404) problem = "PlayStation Store: " + lib::describe_failure(response);
        return {};
    }
    bool ok = false;
    auto root = lib::Json::parse(response.body, &ok);
    if (!ok || !root.is_object()) problem = N_("PlayStation Store: an answer PKG Manager could not read. Try again later.");
    return root;
}

std::string normalized(const std::string& text) {
    std::string out;
    for (unsigned char c : lib::lower(game_metadata_query(text))) {
        if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c >= 128) out += (char)c;
        else out += ' ';
    }
    out = lib::replace_all(out, "\xE2\x84\xA2", " ");
    out = lib::replace_all(out, "\xC2\xAE", " ");
    return lib::collapse_space(out);
}

bool is_game_listing(const lib::Json& link) {
    const std::string category = link["top_category"].str();
    return category == "downloadable_game" || category == "demo" || category == "application";
}

bool is_listing_for(const lib::Json& link, const Item& item) {
    if (is_game_listing(link)) return true;
    const std::string category = link["top_category"].str();
    if (item.category == Category::DLC) return category == "add_on";
    if (item.category == Category::Themes) return category == "theme";
    if (item.category == Category::Avatars) return category == "avatar";
    return false;
}

bool plays_on(const lib::Json& link, const Item& item) {
    if (classic(item)) return true;
    for (const auto& platform : link["playable_platform"].items())
        if (platform.str().find("PS3") != std::string::npos) return true;
    return false;
}

const std::set<std::string> kReleaseWords = {"remastered", "remaster", "edition", "standard", "digital", "complete",
        "definitive", "deluxe", "ps3", "game", "of", "the", "year", "goty", "full", "hd", "psn"};

int name_match(const std::string& store_name, const std::string& name) {
    const std::string a = normalized(store_name), b = normalized(name);
    if (a.empty() || b.empty()) return 0;
    if (a == b) return 2;
    const std::string& longer = a.size() > b.size() ? a : b;
    const std::string& shorter = a.size() > b.size() ? b : a;
    if (longer.compare(0, shorter.size(), shorter) != 0 || longer[shorter.size()] != ' ') return 0;
    for (const std::string& word : lib::split(longer.substr(shorter.size() + 1), ' ')) {
        const bool year = word.size() == 4 && word.find_first_not_of("0123456789") == std::string::npos;
        if (!word.empty() && !year && !kReleaseWords.count(word)) return 0;
    }
    return 1;
}

int listing_score(const lib::Json& link, const Item& item) {
    const std::string id = link["id"].str();
    if (!content_id_valid(id) || !is_listing_for(link, item)) return -1;
    if (!is_game_listing(link) && name_match(link["name"].str(), item.name) == 0) return -1;
    int score = 0;
    if (id.compare(7, 9, item.title_id) == 0) score += 8;
    if (link["top_category"].str() == "downloadable_game") score += 2;
    const std::string type = link["game_contentType"].str();
    if (type == "Full Game" || type == "PSN Game" || type == "Game") score += 1;
    if (normalized(link["name"].str()) == normalized(item.name)) score += 2;
    if (plays_on(link, item)) score += 1;
    if (link["top_category"].str() == "demo" && item.category != Category::Demos) score -= 4;
    return score;
}

std::string find_by_title_id(const Item& item, const Storefront& store, std::string& problem) {
    std::string best;
    int best_score = -1;
    for (int start = 0; start < 500; start += 100) {
        const auto page = get_json("container/" + path_of(store) + item.title_id + "_00?size=100&start=" + std::to_string(start), problem);
        if (!problem.empty()) return "";
        for (const auto& link : page["links"].items()) {
            const std::string id = link["id"].str();
            if (!content_id_valid(id) || id.compare(7, 9, item.title_id) != 0) continue;
            const int score = listing_score(link, item);
            if (score > best_score) { best_score = score; best = id; }
        }
        if (!best.empty() || start + 100 >= page["total_results"].integer()) break;
    }
    return best_score >= 0 ? best : "";
}

lib::Json search(const Storefront& store, const std::string& query, std::string& problem) {
    return get_json("tumbler/" + path_of(store) + lib::url_encode(query) + "?suggested_size=20&mode=game", problem);
}

std::string media_url(const std::string& url) {
    if (!lib::starts_with(url, "https://")) return url;
    const size_t end = url.find('/', 8);
    const std::string host = url.substr(8, end == std::string::npos ? std::string::npos : end - 8);
    const std::string suffix = ".dl.playstation.net";
    if (host.size() > suffix.size() && host.compare(host.size() - suffix.size(), suffix.size(), suffix) == 0)
        return "http://" + url.substr(8);
    return url;
}

std::string join_values(const lib::Json& values, const char* separator = ", ") {
    std::string out;
    for (const auto& v : values.items()) {
        const std::string text = lib::trim(v.str());
        if (text.empty()) continue;
        if (!out.empty()) out += separator;
        out += text;
    }
    return out;
}

const char* const kNotFound = N_("Not found on the PlayStation Store. Use Options > Find game info to search by name.");

MetadataResult store_lookup(const Item& item, bool quick) {
    MetadataResult result;
    const auto stores = storefronts(item);
    if (content_id_valid(item.content_id)) {
        MetadataResult found = fetch_game_metadata(item, item.content_id);
        if (found.problem != kNoLongerListed) return found;
    }
    if (title_id_valid(item.title_id)) for (size_t s = 0; s < stores.size() && s < (quick ? 1u : 2u); ++s) {
        const std::string id = find_by_title_id(item, stores[s], result.problem);
        if (!result.problem.empty()) return result;
        if (id.empty() || id == item.content_id) continue;
        MetadataResult found = fetch_game_metadata(item, id);
        if (found.problem != kNoLongerListed) return found;
    }
    const std::string query = quick ? "" : game_metadata_query(item.name);
    for (size_t s = 0; s < stores.size() && s < 2 && !query.empty(); ++s) {
        const auto found = search(stores[s], query, result.problem);
        if (!result.problem.empty()) return result;
        std::string by_name;
        int best = 0;
        for (const auto& link : found["links"].items()) {
            const std::string id = link["id"].str();
            if (!content_id_valid(id) || !is_listing_for(link, item)) continue;
            if (id.compare(7, 9, item.title_id) == 0 && is_game_listing(link)) return fetch_game_metadata(item, id);
            const int match = name_match(link["name"].str(), query);
            if (match == 0 || !plays_on(link, item)) continue;
            if (link["top_category"].str() == "demo" && item.category != Category::Demos) continue;
            const int score = match * 10 + (link["top_category"].str() == "downloadable_game" ? 2 : 0);
            if (score > best) { best = score; by_name = id; }
        }
        if (!by_name.empty()) return fetch_game_metadata(item, by_name);
    }
    result.problem = kNotFound;
    return result;
}
}

std::string game_metadata_query(const std::string& name) {
    std::string query = lib::decode_entities(name);
    const size_t tags = query.find('[');
    if (tags != std::string::npos && tags > 0) query.resize(tags);
    for (;;) {
        query = lib::trim(query);
        if (query.empty() || query.back() != ')') break;
        const size_t open = query.rfind('(');
        if (open == std::string::npos || open == 0) break;
        query.resize(open);
    }
    query = lib::replace_all(query, "\xE2\x84\xA2", "");
    query = lib::replace_all(query, "\xC2\xAE", "");
    return lib::collapse_space(query);
}

uint64_t store_refusal_ms_left() {
    const uint64_t now = pal::clock().now_ms(), until = g_refused_until;
    return until > now ? until - now : 0;
}

bool needs_game_metadata(const Item& item) {
    const bool sold = item.category != Category::Homebrew && item.category != Category::Emulators;
    return sold && !metadata_key(item).empty() && !item.metadata_checked;
}

MetadataResult auto_game_metadata(const Item& item, bool quick) {
    MetadataResult result;
    if (!needs_game_metadata(item)) return result;
    MetadataResult store = store_lookup(item, quick);
    result.retry_later = store.problem == kRefused || lib::starts_with(store.problem, "PlayStation Store:");
    result.fields = store.problem.empty() ? store.fields : lib::Json::object();
    if (quick && store.problem == kNotFound) result.fields.set("quick_checked", lib::Json(true));
    else if (!result.retry_later) result.fields.set("checked", lib::Json(true));
    if (result.fields["screenshots"].items().empty()) {
        const lib::Json open = open_media(item);
        if (!open["screenshots"].items().empty()) {
            result.fields.set("screenshots", open["screenshots"]);
            if (result.fields["metadata_source"].str().empty()) result.fields.set("metadata_source", open["metadata_source"]);
        }
    }
    auto artwork = lib::Json::array();
    if (!item.disc_image() && package_has_background(item.url)) artwork.push(lib::Json("pkg:" + item.url));
    result.fields.set("artwork", artwork);
    LOG("metadata: %s: store %s, %d screenshots, %d artwork", metadata_key(item).c_str(),
        store.problem.empty() ? "found" : store.problem.c_str(), (int)result.fields["screenshots"].items().size(),
        (int)artwork.items().size());
    if (result.retry_later && result.fields["metadata_source"].str().empty() && artwork.items().empty())
        result.problem = store.problem;
    return result;
}

std::string store_cover_url(const Item& item) {
    if (!content_id_valid(item.content_id)) return "";
    std::string problem;
    const auto product = get_json("container/" + path_of(storefront_of(item.content_id)) + item.content_id, problem);
    for (const auto& image : product["images"].items())
        if (image["type"].integer() == 1 && lib::starts_with(image["url"].str(), "http")) return media_url(image["url"].str());
    return "";
}

std::string store_cover_image_url(const Item& item, int size) {
    if (!content_id_valid(item.content_id)) return "";
    const std::string n = std::to_string(size);
    return std::string(kApi) + "container/" + path_of(storefront_of(item.content_id)) + item.content_id + "/image?w=" + n +
           "&h=" + n;
}

MetadataSearch search_game_metadata(const Item& item, const std::string& name) {
    MetadataSearch result;
    std::set<std::string> seen;
    for (const Storefront& store : storefronts(item)) {
        const auto found = search(store, name, result.problem);
        if (!result.problem.empty()) return result;
        for (const auto& link : found["links"].items()) {
            const std::string id = link["id"].str();
            if (!content_id_valid(id) || !is_game_listing(link) || !seen.insert(id).second) continue;
            std::string about = join_values(link["playable_platform"], "/");
            const std::string type = link["game_contentType"].str();
            if (!type.empty()) about += (about.empty() ? "" : ", ") + type;
            about += (about.empty() ? "" : ", ") + id.substr(7, 9) + " (" + store.name + ")";
            result.matches.push_back({id, lib::trim(link["name"].str()), about});
        }
    }
    if (result.matches.empty()) result.problem = N_("No PlayStation Store matches. Try another game name.");
    return result;
}

std::string store_description_text(const std::string& html) {
    std::string out;
    for (size_t i = 0; i < html.size();) {
        if (html[i] == '<') {
            const size_t end = html.find('>', i);
            if (end == std::string::npos) break;
            const std::string tag = lib::lower(html.substr(i + 1, end - i - 1));
            if (lib::starts_with(tag, "br") || tag == "/p" || tag == "/li" || tag == "/div") out += '\n';
            else if (tag == "li" || lib::starts_with(tag, "li ")) out += "\xE2\x80\xA2 ";
            i = end + 1;
            continue;
        }
        out += html[i++];
    }
    out = lib::decode_entities(out);
    std::string text, line;
    int blank = 0;
    const auto flush = [&] {
        const std::string trimmed = lib::trim(line);
        line.clear();
        if (trimmed.empty()) { ++blank; return; }
        if (!text.empty()) text += blank > 0 ? "\n\n" : "\n";
        text += trimmed;
        blank = 0;
    };
    for (char c : out) {
        if (c == '\n') flush();
        else if (c != '\r') line += c;
    }
    flush();
    return text;
}

MetadataResult parse_game_metadata(const std::string& content_id, const lib::Json& product) {
    MetadataResult result;
    if (!content_id_valid(content_id) || !product.is_object() || product["id"].str() != content_id) {
        result.problem = N_("That PlayStation Store entry could not be read.");
        return result;
    }
    auto fields = lib::Json::object();
    fields.set("metadata_source", kProductPage + content_id);
    fields.set("checked", lib::Json(true));
    const std::string description = store_description_text(product["long_desc"].str());
    if (!description.empty()) fields.set("description", description);
    const std::string publisher = lib::trim(product["provider_name"].str());
    if (!publisher.empty()) fields.set("publisher", publisher);
    const std::string date = product["release_date"].str();
    if (date.size() >= 10 && !game_date(date.substr(0, 10)).empty()) {
        fields.set("release_date", date.substr(0, 10));
        fields.set("release_date_scope", std::string("PlayStation Store (") + storefront_of(content_id).name + ")");
    }
    const auto& meta = product["metadata"];
    std::string genres = join_values(meta["genre"]["values"]);
    if (genres.empty()) genres = join_values(meta["game_genre"]["values"]);
    if (!genres.empty()) fields.set("genres", genres);
    const std::string players = join_values(meta["cn_numberOfPlayers"]["values"]);
    if (!players.empty()) fields.set("players", players + (players == "1" ? " player" : " players"));
    const std::string rating = lib::trim(product["content_rating"]["description"].str());
    if (!rating.empty()) fields.set("rating", rating);
    const auto web = [](const std::string& url) { return lib::is_web_url(url); };
    auto screenshots = lib::Json::array();
    std::set<std::string> seen;
    for (const auto& shot : product["mediaList"]["screenshots"].items()) {
        const std::string url = shot["url"].str();
        if (web(url) && seen.insert(url).second && screenshots.items().size() < kMaxScreenshots) screenshots.push(lib::Json(media_url(url)));
    }
    if (!screenshots.items().empty()) fields.set("screenshots", screenshots);
    result.fields = fields;
    return result;
}

MetadataResult fetch_game_metadata(const Item& item, const std::string& content_id) {
    (void)item;
    MetadataResult result;
    if (!content_id_valid(content_id)) { result.problem = N_("Invalid PlayStation Store content ID."); return result; }
    bool missing = false;
    const auto product = get_json("container/" + path_of(storefront_of(content_id)) + content_id, result.problem, &missing);
    if (!result.problem.empty()) return result;
    if (missing) { result.problem = kNoLongerListed; return result; }
    return parse_game_metadata(content_id, product);
}

namespace {
std::mutex g_info_lock, g_write_lock;
std::vector<std::pair<int, lib::Json>> g_info_recent;
constexpr size_t kInfoRecent = 4;
std::set<int> g_info_reading;

std::string info_dir() { return lib::join_path(pal::storage().data_root(), "Info"); }

int bucket_of(const std::string& key) {
    uint32_t h = 2166136261u;
    for (unsigned char c : key) h = (h ^ c) * 16777619u;
    return (int)(h & 0xFF);
}
std::string bucket_path(int bucket) {
    char name[16];
    snprintf(name, sizeof name, "%02x.jz", bucket);
    return lib::join_path(info_dir(), name);
}

lib::Json read_bucket(int bucket) {
    std::string data;
    if (!lib::read_file(bucket_path(bucket), data, 16 << 20) || data.size() < 8 || data.compare(0, 4, "FPI1") != 0)
        return lib::Json::object();
    const mz_ulong size = (mz_ulong)((unsigned char)data[4] << 24 | (unsigned char)data[5] << 16 |
                                     (unsigned char)data[6] << 8 | (unsigned char)data[7]);
    if (size == 0 || size > (64u << 20)) return lib::Json::object();
    std::string text(size, '\0');
    mz_ulong out = size;
    if (mz_uncompress((unsigned char*)&text[0], &out, (const unsigned char*)data.data() + 8, (mz_ulong)(data.size() - 8)) != MZ_OK ||
        out != size)
        return lib::Json::object();
    bool ok = false;
    auto root = lib::Json::parse(text, &ok);
    return ok && root.is_object() ? root : lib::Json::object();
}

bool write_bucket(int bucket, const lib::Json& root) {
    const std::string text = root.dump(false);
    mz_ulong packed = mz_compressBound((mz_ulong)text.size());
    std::string data(8 + packed, '\0');
    data.replace(0, 4, "FPI1");
    for (int i = 0; i < 4; ++i) data[4 + i] = (char)(text.size() >> (24 - 8 * i));
    if (mz_compress2((unsigned char*)&data[8], &packed, (const unsigned char*)text.data(), (mz_ulong)text.size(), 6) != MZ_OK)
        return false;
    data.resize(8 + packed);
    lib::make_dirs(info_dir());
    return lib::write_file_atomic(bucket_path(bucket), data);
}

lib::Json* recent(int bucket) {
    for (size_t i = 0; i < g_info_recent.size(); ++i)
        if (g_info_recent[i].first == bucket) {
            if (i) std::rotate(g_info_recent.begin(), g_info_recent.begin() + i, g_info_recent.begin() + i + 1);
            return &g_info_recent.front().second;
        }
    return nullptr;
}
void remember(int bucket, lib::Json root, bool newer) {
    if (lib::Json* found = recent(bucket)) {
        if (newer) *found = std::move(root);
        return;
    }
    g_info_recent.insert(g_info_recent.begin(), {bucket, std::move(root)});
    if (g_info_recent.size() > kInfoRecent) g_info_recent.pop_back();
}

lib::Json bucket_contents(int bucket) {
    {
        std::lock_guard<std::mutex> lock(g_info_lock);
        if (lib::Json* found = recent(bucket)) return *found;
    }
    lib::Json root = read_bucket(bucket);
    std::lock_guard<std::mutex> lock(g_info_lock);
    remember(bucket, root, false);
    if (lib::Json* found = recent(bucket)) return *found;
    return root;
}

bool merge_into_buckets(const std::vector<std::pair<std::string, lib::Json>>& entries) {
    std::map<int, std::vector<const std::pair<std::string, lib::Json>*>> by_bucket;
    for (const auto& entry : entries)
        if (!entry.first.empty()) by_bucket[bucket_of(entry.first)].push_back(&entry);
    bool ok = true;
    for (const auto& [bucket, list] : by_bucket) {
        std::lock_guard<std::mutex> writing(g_write_lock);
        lib::Json root = bucket_contents(bucket);
        for (const auto* entry : list) {
            lib::Json merged = root[entry->first].is_object() ? root[entry->first] : lib::Json::object();
            for (const auto& [name, value] : entry->second.members()) merged.set(name, value);
            root.set(entry->first, merged);
        }
        ok = write_bucket(bucket, root) && ok;
        std::lock_guard<std::mutex> lock(g_info_lock);
        remember(bucket, std::move(root), true);
    }
    return ok;
}
}

bool save_game_metadata(const Item& item, const lib::Json& fields) {
    return save_game_metadata_batch({{metadata_key(item), fields}});
}

bool save_game_metadata_batch(const std::vector<std::pair<std::string, lib::Json>>& entries) {
    return merge_into_buckets(entries);
}

lib::Json load_game_metadata(const Item& item) {
    const std::string key = metadata_key(item);
    if (key.empty()) return lib::Json::object();
    const lib::Json root = bucket_contents(bucket_of(key));
    const lib::Json& found = root[key];
    return found.is_object() ? found : lib::Json::object();
}

bool peek_game_metadata(const Item& item, lib::Json& out) {
    const std::string key = metadata_key(item);
    if (key.empty()) return false;
    const int bucket = bucket_of(key);
    std::unique_lock<std::mutex> lock(g_info_lock, std::try_to_lock);
    if (!lock.owns_lock()) return false;
    if (lib::Json* found = recent(bucket)) {
        out = (*found)[key].is_object() ? (*found)[key] : lib::Json::object();
        return true;
    }
    if (g_info_reading.insert(bucket).second)
        lib::run_async([bucket] {
            lib::Json root = read_bucket(bucket);
            {
                std::lock_guard<std::mutex> lock(g_info_lock);
                remember(bucket, std::move(root), false);
                g_info_reading.erase(bucket);
            }
            lib::request_redraw();
        });
    return false;
}

namespace {
std::mutex g_local_lock;
std::shared_ptr<const lib::Json> g_local;
}

void set_local_metadata(const lib::Json& root) {
    auto copy = root.is_object() ? std::make_shared<const lib::Json>(root) : nullptr;
    std::lock_guard<std::mutex> l(g_local_lock);
    g_local = std::move(copy);
}

void apply_game_metadata(Item& item, const lib::Json& fields) {
    apply_metadata(item, fields);
    std::shared_ptr<const lib::Json> local;
    {
        std::lock_guard<std::mutex> l(g_local_lock);
        local = g_local;
    }
    if (local) apply_metadata(item, (*local)[item.title_id]);
}
}
