#include "store/open_media.h"

#include <time.h>

#include <algorithm>
#include <cstring>
#include <cctype>
#include <list>
#include <memory>
#include <mutex>
#include <set>

#include "core/fs.h"
#include "core/log.h"
#include "core/text.h"
#include "net/client.h"
#include "net/http.h"
#include "store/endpoints.h"
#include "pal/services.h"
#include "store/metadata.h"

namespace store {
namespace {

constexpr int64_t kIndexMaxAge = 30 * 24 * 3600;

std::string key_of(const std::string& name) {
    std::string plain;
    int depth = 0;
    for (char c : lib::decode_entities(name)) {
        if (c == '(' || c == '[') { ++depth; continue; }
        if (c == ')' || c == ']') { if (depth) --depth; continue; }
        if (!depth) plain += c;
    }
    std::string spaced;
    for (unsigned char c : lib::lower(plain)) spaced += (std::isalnum(c) || c >= 128) ? (char)c : ' ';
    std::string out;
    for (const std::string& word : lib::split(lib::collapse_space(spaced), ' ')) {
        if (word.empty() || word == "the") continue;
        if (!out.empty()) out += ' ';
        out += word;
    }
    return out;
}

const char* libretro_repo(const Item& item) {
    switch (item.category) {
        case Category::Games: return "Sony_-_PlayStation_3";
        case Category::PS1: return "Sony_-_PlayStation";
        case Category::PS2: return "Sony_-_PlayStation_2";
        case Category::PSP: return "Sony_-_PlayStation_Portable";
        default: return nullptr;
    }
}

struct Index {
    std::vector<std::pair<std::string, std::string>> by_key;
};
using IndexPtr = std::shared_ptr<const Index>;

std::mutex g_index_lock;
std::list<std::pair<std::string, IndexPtr>> g_indexes;
constexpr size_t kIndexesKept = 2;

IndexPtr make_index(std::vector<std::pair<std::string, std::string>> entries) {
    std::sort(entries.begin(), entries.end());
    auto index = std::make_shared<Index>();
    index->by_key = std::move(entries);
    return index;
}

IndexPtr index_of_names(const std::vector<std::string>& names) {
    std::vector<std::pair<std::string, std::string>> entries;
    entries.reserve(names.size());
    for (const auto& name : names)
        if (!name.empty()) entries.emplace_back(key_of(name), name);
    return make_index(std::move(entries));
}

std::vector<std::string> png_names(const std::string& listing) {
    std::vector<std::string> out;
    const std::string marker = "\"path\":";
    for (size_t at = listing.find(marker); at != std::string::npos; at = listing.find(marker, at)) {
        at += marker.size();
        while (at < listing.size() && (listing[at] == ' ' || listing[at] == '\n' || listing[at] == '\r' || listing[at] == '\t')) ++at;
        if (at >= listing.size() || listing[at] != '"') continue;
        ++at;
        size_t end = at;
        while (end < listing.size() && listing[end] != '"') end += listing[end] == '\\' ? 2 : 1;
        if (end >= listing.size()) break;
        std::string path = listing.substr(at, end - at);
        if (path.find('\\') != std::string::npos) path = lib::Json::parse("\"" + path + "\"").str();
        if (path.size() > 4 && path.compare(path.size() - 4, 4, ".png") == 0) out.push_back(path.substr(0, path.size() - 4));
        at = end;
    }
    return out;
}

std::string get_text(const std::string& url, bool& ok) {
    auto response = lib::http_request(lib::make_request(lib::Fetch::Index, url));
    ok = response.ok();
    if (!ok) LOG("open media: %s: %s", url.c_str(), lib::describe_failure(response).c_str());
    return std::move(response.body);
}

IndexPtr read_index_file(const std::string& path, int64_t& fetched) {
    std::string text;
    if (!lib::read_file(path, text, 16 * 1024 * 1024)) return nullptr;
    std::vector<std::pair<std::string, std::string>> entries;
    size_t at = text.find('\n');
    fetched = atoll(text.substr(0, at).c_str());
    while (at != std::string::npos && at + 1 < text.size()) {
        const size_t start = at + 1;
        at = text.find('\n', start);
        const std::string line = text.substr(start, at == std::string::npos ? std::string::npos : at - start);
        const size_t tab = line.find('\t');
        if (tab != std::string::npos) entries.emplace_back(line.substr(0, tab), line.substr(tab + 1));
    }
    auto index = std::make_shared<Index>();
    index->by_key = std::move(entries);
    return index;
}

void write_index_file(const std::string& path, const Index& index, int64_t fetched) {
    std::string out = std::to_string((long long)fetched);
    for (const auto& [key, name] : index.by_key) out += "\n" + key + "\t" + name;
    lib::make_dirs(lib::parent_dir(path));
    lib::write_file_atomic(path, out);
}

IndexPtr fetch_index(const std::string& repo, const std::string& folder, bool& answered) {
    const std::string api = endpoints::libretro_tree_api(repo);
    bool ok = false;
    const std::string top_text = get_text(api + "master", ok);
    const lib::Json top = ok ? lib::Json::parse(top_text) : lib::Json();
    std::string sha;
    for (const auto& entry : top["tree"].items())
        if (entry["path"].str() == folder) sha = entry["sha"].str();
    answered = top["tree"].is_array();
    if (sha.empty()) return index_of_names({});
    const std::string listing = get_text(api + sha, ok);
    answered = ok && listing.find("\"tree\"") != std::string::npos;
    return index_of_names(png_names(listing));
}

thread_local bool t_index_unanswered = false;

IndexPtr libretro_index(const std::string& repo, const std::string& folder) {
    t_index_unanswered = false;
    std::lock_guard<std::mutex> lock(g_index_lock);
    const std::string id = repo + "-" + folder;
    for (auto it = g_indexes.begin(); it != g_indexes.end(); ++it)
        if (it->first == id) {
            g_indexes.splice(g_indexes.begin(), g_indexes, it);
            return it->second;
        }
    const std::string dir = lib::join_path(pal::storage().data_root(), "OpenMedia");
    const std::string path = lib::join_path(dir, id + ".idx");
    int64_t fetched = 0;
    IndexPtr index = read_index_file(path, fetched);
    if (!index) {
        std::string text;
        if (lib::read_file(lib::join_path(dir, id + ".txt"), text, 16 * 1024 * 1024)) {
            std::vector<std::string> names = lib::split(text, '\n');
            fetched = names.empty() ? 0 : atoll(names[0].c_str());
            if (!names.empty()) names.erase(names.begin());
            index = index_of_names(names);
            write_index_file(path, *index, fetched);
            lib::remove_file(lib::join_path(dir, id + ".txt"));
        }
    }
    if (!index || time(nullptr) - fetched >= kIndexMaxAge) {
        bool answered = false;
        IndexPtr fresh = fetch_index(repo, folder, answered);
        if (answered) {
            index = fresh;
            write_index_file(path, *index, (int64_t)time(nullptr));
        } else if (!index) {
            index = index_of_names({});
            t_index_unanswered = true;
            return index;
        }
    }
    g_indexes.emplace_front(id, index);
    if (g_indexes.size() > kIndexesKept) g_indexes.pop_back();
    return index;
}

std::string libretro_url(const std::string& repo, const std::string& folder, const std::string& name) {
    return endpoints::libretro_file(repo, folder, lib::url_encode(name + ".png"));
}

std::string loose_key(const std::string& key) {
    static const char* const kRoman[] = {"ii", "iii", "iv", "v", "vi", "vii", "viii", "ix", "x"};
    std::string out;
    for (const std::string& word : lib::split(key, ' ')) {
        if (!out.empty()) out += ' ';
        bool numeral = false;
        for (int i = 0; i < 9 && !numeral; ++i)
            if (word == kRoman[i]) {
                out += std::to_string(i + 2);
                numeral = true;
            }
        if (!numeral) out += word;
    }
    return out;
}
std::string without_spaces(const std::string& s) {
    std::string out;
    for (char c : s)
        if (c != ' ') out += c;
    return out;
}

std::string without_version(const std::string& name) {
    const std::string lower = lib::lower(name);
    for (const char* console : {" psp", " ps2", " ps1", " psx"})
        if (lib::ends_with(lower, console) && lower.size() > strlen(console) + 3) return name.substr(0, name.size() - strlen(console));
    if (!lib::ends_with(lower, " version")) return name;
    static const char* const kWhich[] = {"english", "french", "german", "spanish", "italian", "dutch", "portuguese",
                                         "portugese", "uk", "us", "japanese", "nordic", "russian", "polish"};
    for (const char* which : kWhich) {
        for (const char* dash : {" - ", " "}) {
            const std::string tail = std::string(dash) + which + " version";
            if (lib::ends_with(lower, tail)) return name.substr(0, name.size() - tail.size());
        }
    }
    return name;
}

std::string best_of(const Item& item, const std::vector<const std::string*>& names) {
    const std::string region = region_label(item.region);
    const char* tag = region == "USA" ? "(USA" : region == "EUR" ? "(Europe" : region == "JAP" ? "(Japan" : region == "ASIA" ? "(Asia" : "";
    std::string best;
    int best_score = -1;
    for (const std::string* candidate : names) {
        const std::string& name = *candidate;
        int score = 0;
        if (*tag && name.find(tag) != std::string::npos) score += 4;
        bool special = false;
        for (const char* s : {"(Demo", "(Beta", "(Proto", "(Sample", "(Kiosk", "(Taikenban"})
            if (name.find(s) != std::string::npos) special = true;
        if (!special) score += 2;
        if (std::count(name.begin(), name.end(), '(') <= 1) score += 1;
        if (score > best_score || (score == best_score && name < best)) { best_score = score; best = name; }
    }
    return best;
}

std::string best_match(const Item& item, const Index& index) {
    const std::string query = game_metadata_query(item.name);
    const std::string wanted = key_of(query);
    if (wanted.empty()) return "";
    const auto range = std::equal_range(index.by_key.begin(), index.by_key.end(), std::make_pair(wanted, std::string()),
        [](const std::pair<std::string, std::string>& a, const std::pair<std::string, std::string>& b) { return a.first < b.first; });
    std::vector<const std::string*> names;
    for (auto it = range.first; it != range.second; ++it) names.push_back(&it->second);
    if (!names.empty()) return best_of(item, names);

    const std::string loose = loose_key(key_of(without_version(query)));
    const std::string flat = without_spaces(loose);
    if (flat.size() < 4) return "";
    std::vector<const std::string*> same, longer;
    std::string longer_key;
    bool one_game = true;
    for (const auto& entry : index.by_key) {
        const std::string candidate = loose_key(entry.first);
        if (without_spaces(candidate) == flat) {
            same.push_back(&entry.second);
        } else if (flat.size() >= 8 && candidate.size() > loose.size() + 1 &&
                   candidate.compare(0, loose.size(), loose) == 0 && candidate[loose.size()] == ' ' &&
                   !std::isdigit((unsigned char)candidate[loose.size() + 1])) {
            if (longer_key.empty()) longer_key = candidate;
            else if (candidate != longer_key) one_game = false;
            longer.push_back(&entry.second);
        }
    }
    if (!same.empty()) return best_of(item, same);
    if (!longer.empty() && one_game) return best_of(item, longer);
    return "";
}

}

std::string libretro_match(const Item& item, const std::vector<std::string>& names) {
    return best_match(item, *index_of_names(names));
}

std::string libretro_boxart(const Item& item, bool* answered) {
    if (answered) *answered = true;
    const char* repo = libretro_repo(item);
    if (!repo) return "";
    const IndexPtr index = libretro_index(repo, "Named_Boxarts");
    if (answered) *answered = !t_index_unanswered;
    const std::string name = best_match(item, *index);
    return name.empty() ? "" : libretro_url(repo, "Named_Boxarts", name);
}

namespace {

struct TitleRef {
    uint64_t key;
    char id[10];
};
struct Titles {
    std::vector<TitleRef> discs;
    std::vector<TitleRef> by_id;
};
using TitlesPtr = std::shared_ptr<const Titles>;

uint64_t name_hash(const std::string& name) {
    const std::string key = key_of(game_metadata_query(without_version(name)));
    if (key.empty()) return 0;
    uint64_t h = 1469598103934665603ull;
    for (unsigned char c : key) h = (h ^ c) * 1099511628211ull;
    return h;
}

TitlesPtr parse_titles(const std::string& text) {
    auto titles = std::make_shared<Titles>();
    size_t at = 0;
    while (at < text.size()) {
        size_t end = text.find('\n', at);
        if (end == std::string::npos) end = text.size();
        const size_t eq = text.find(" = ", at);
        if (eq != std::string::npos && eq < end && eq - at == 9) {
            TitleRef ref;
            memcpy(ref.id, text.data() + at, 9);
            ref.id[9] = 0;
            std::string name = text.substr(eq + 3, end - eq - 3);
            while (!name.empty() && (name.back() == '\r' || name.back() == ' ')) name.pop_back();
            ref.key = name_hash(name);
            if (ref.key) {
                titles->by_id.push_back(ref);
                if (ref.id[0] == 'B') titles->discs.push_back(ref);
            }
        }
        at = end + 1;
    }
    std::sort(titles->discs.begin(), titles->discs.end(), [](const TitleRef& a, const TitleRef& b) { return a.key < b.key; });
    std::sort(titles->by_id.begin(), titles->by_id.end(), [](const TitleRef& a, const TitleRef& b) { return strcmp(a.id, b.id) < 0; });
    return titles;
}

std::vector<std::string> twins_of(const Titles& titles, const Item& item, size_t limit) {
    if (item.title_id.size() != 9 || item.title_id[0] != 'N') return {};
    uint64_t key = 0;
    const auto own = std::lower_bound(titles.by_id.begin(), titles.by_id.end(), item.title_id,
                                      [](const TitleRef& a, const std::string& id) { return strcmp(a.id, id.c_str()) < 0; });
    if (own != titles.by_id.end() && item.title_id == own->id) key = own->key;
    if (!key) key = name_hash(item.name);
    if (!key) return {};
    const char region = item.title_id[2];
    auto rank = [region](const char* id) {
        const char r = id[2];
        if (r == region || (region == 'J' && r == 'J')) return 0;
        if (r == 'U') return 1;
        if (r == 'E') return 2;
        return 3;
    };
    std::vector<const TitleRef*> found;
    for (auto it = std::lower_bound(titles.discs.begin(), titles.discs.end(), key,
                                    [](const TitleRef& a, uint64_t k) { return a.key < k; });
         it != titles.discs.end() && it->key == key; ++it)
        found.push_back(&*it);
    std::sort(found.begin(), found.end(), [&](const TitleRef* a, const TitleRef* b) {
        const int ra = rank(a->id), rb = rank(b->id);
        return ra != rb ? ra < rb : strcmp(a->id, b->id) < 0;
    });
    std::vector<std::string> out;
    for (const TitleRef* ref : found) {
        if (out.size() + 1 >= limit && rank(ref->id) == 0 && region != 'U') continue;
        if (out.size() >= limit) break;
        out.emplace_back(ref->id);
    }
    return out;
}

std::mutex g_titles_lock;
TitlesPtr g_titles;
int64_t g_titles_failed_at = 0;

TitlesPtr gametdb_titles(bool& answered) {
    answered = true;
    std::lock_guard<std::mutex> lock(g_titles_lock);
    if (g_titles) return g_titles;
    const std::string path = lib::join_path(lib::join_path(pal::storage().data_root(), "OpenMedia"), "ps3tdb.txt");
    std::string text;
    int64_t fetched = 0;
    if (lib::read_file(path, text, 4 * 1024 * 1024)) fetched = atoll(text.c_str());
    const int64_t now = (int64_t)time(nullptr);
    if ((text.empty() || now - fetched >= kIndexMaxAge) && now - g_titles_failed_at > 600) {
        bool ok = false;
        std::string fresh = get_text(endpoints::gametdb_titles(), ok);
        if (ok && fresh.find(" = ") != std::string::npos) {
            text = std::to_string((long long)now) + "\n" + fresh;
            lib::make_dirs(lib::parent_dir(path));
            lib::write_file_atomic(path, text);
        } else {
            g_titles_failed_at = now;
        }
    }
    if (text.empty()) {
        answered = false;
        return std::make_shared<Titles>();
    }
    g_titles = parse_titles(text);
    LOG("covers: GameTDB knows %u PS3 titles, %u of them discs", (unsigned)g_titles->by_id.size(),
        (unsigned)g_titles->discs.size());
    return g_titles;
}

}

std::vector<std::string> gametdb_disc_twins(const Item& item, size_t limit, bool* answered) {
    if (answered) *answered = true;
    if (item.category != Category::Games || item.title_id.size() != 9 || item.title_id[0] != 'N') return {};
    bool ok = true;
    const TitlesPtr titles = gametdb_titles(ok);
    if (answered) *answered = ok;
    return twins_of(*titles, item, limit);
}

std::vector<std::string> gametdb_disc_twins_in(const std::string& titles, const Item& item, size_t limit) {
    return twins_of(*parse_titles(titles), item, limit);
}

lib::Json open_media(const Item& item) {
    if (const char* repo = libretro_repo(item)) {
        auto shots = lib::Json::array();
        std::string found;
        for (const char* folder : {"Named_Snaps", "Named_Titles"}) {
            const std::string name = best_match(item, *libretro_index(repo, folder));
            if (name.empty()) continue;
            shots.push(lib::Json(libretro_url(repo, folder, name)));
            found = name;
        }
        if (!shots.items().empty()) {
            auto fields = lib::Json::object();
            fields.set("screenshots", shots);
            fields.set("metadata_source", endpoints::libretro_repo_page(repo));
            LOG("open media: %s: libretro-thumbnails \"%s\"", item.title_id.c_str(), found.c_str());
            return fields;
        }
    }
    return lib::Json::object();
}

}
