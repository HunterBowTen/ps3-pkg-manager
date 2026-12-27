#include "store/catalog.h"
#include "core/i18n.h"
#include "store/catalog_detail.h"
#include "store/covers.h"
#include "store/metadata.h"

#include <ctype.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include <algorithm>
#include <atomic>
#include <functional>
#include <iterator>
#include <string_view>
#include <unordered_map>

#include "core/fs.h"
#include "core/log.h"
#include "core/out_of_memory.h"
#include "core/sha256.h"
#include "core/text.h"
#include "net/url.h"
#include "content/api/backend.h"
#include "pal/services.h"

namespace store {

namespace detail {

const CategoryInfo kCategories[] = {
    {"PS1", "PS1.json", "ps1", nullptr},
    {"PS2", "PS2.json", "ps2", nullptr},
    {"PSP", "PSP.json", "psp", nullptr},
    {N_("Games"), "GAMES.json", "games", "pkgi_games.txt"},
    {N_("Apps"), "APPS.json", "apps", "pkgi_apps.txt"},
    {N_("Updates"), "UPDATES.json", "updates", "pkgi_updates.txt"},
    {"DLC", "DLC.json", "dlc", "pkgi_dlcs.txt"},
    {N_("Demos"), "DEMOS.json", "demos", "pkgi_demos.txt"},
    {"Homebrew", "HOMEBREW.json", "homebrew", nullptr},
    {N_("Emulators"), "EMULATORS.json", "emulators", "pkgi_emulators.txt"},
    {N_("Themes"), "THEMES.json", "themes", "pkgi_themes.txt"},
    {N_("Avatars"), "AVATARS.json", "avatars", "pkgi_avatars.txt"},
    {N_("Tools"), "TOOLS.json", "tools", "pkgi_tools.txt"},
    {N_("Other"), "OTHER.json", "other", "pkgi.txt"},
};
static_assert(sizeof kCategories / sizeof kCategories[0] == (size_t)Category::Count, "one entry per category");
const char* const kConfigSpelling[] = {"PS1", "PS2", "PSP", "games", "apps", "updates", "DLC", "demos",
                                 "homebrew", "emulators", "themes", "avatars", "tools", "other"};

}

using detail::kCategories;
using detail::text_of;

std::string game_date(const std::string& value) {
    const std::string s = lib::trim(value);
    if (s.size() != 4 && s.size() != 7 && s.size() != 10) return "";
    for (size_t i = 0; i < s.size(); ++i) {
        if (i == 4 || i == 7) { if (s[i] != '-') return ""; }
        else if (s[i] < '0' || s[i] > '9') return "";
    }
    const int year = atoi(s.c_str());
    if (year < 1970 || year > 2199) return "";
    if (s.size() == 4) return s;
    const int month = atoi(s.c_str() + 5);
    const int days[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    if (month < 1 || month > 12) return "";
    if (s.size() == 7) return s;
    const int day = atoi(s.c_str() + 8);
    const bool leap = year % 4 == 0 && (year % 100 != 0 || year % 400 == 0);
    if (day < 1 || day > days[month - 1] + (month == 2 && leap ? 1 : 0)) return "";
    return s;
}

uint64_t homebrew_popularity(const ItemDetails& d) {
    if (d.month_rank > 0) return (uint64_t(1) << 40) - (uint64_t)d.month_rank;
    return d.downloads;
}

static const ItemDetails kNoDetails;

const ItemDetails& Item::details() const { return details_.get() ? *details_.get() : kNoDetails; }

void apply_metadata(Item& item, const lib::Json& v) {
    if (!v.is_object()) return;
    const auto set = [&](const char* key, std::string ItemDetails::*field, bool utf8 = false) {
        if (!v.has(key)) return;
        std::string value = text_of(v[key]);
        item.edit_details().*field = utf8 ? lib::to_utf8(value) : std::move(value);
    };
    if (v.has("homebrew_category")) {
        std::string& group_of = item.edit_details().homebrew_category;
        group_of = "Other";
        for (const auto& group : homebrew_categories())
            if (group != "All" && lib::iequals(group, v["homebrew_category"].str())) group_of = group;
    }
    if (v.has("release_date")) {
        ItemDetails& d = item.edit_details();
        d.release_date = game_date(text_of(v["release_date"]));
        d.release_date_scope = text_of(v["release_date_scope"]);
    }
    set("metadata_source", &ItemDetails::metadata_source);
    set("description", &ItemDetails::description, true);
    set("developer", &ItemDetails::developer);
    set("publisher", &ItemDetails::publisher);
    set("genres", &ItemDetails::genres);
    set("players", &ItemDetails::players);
    set("languages", &ItemDetails::languages);
    set("rating", &ItemDetails::rating);
    const auto pictures = [](const lib::Json& list, std::vector<std::string>& out) {
        out.clear();
        for (const auto& entry : list.items()) {
            const std::string ref = entry.str();
            if (lib::is_web_url(ref) || lib::starts_with(ref, "pkg:"))
                out.push_back(ref);
        }
    };
    if (v.has("screenshots")) pictures(v["screenshots"], item.edit_details().screenshots);
    if (v.has("artwork")) pictures(v["artwork"], item.edit_details().artwork);
    if (v.has("checked")) item.metadata_checked = v["checked"].boolean();
}

std::string metadata_key(const Item& item) { return item.content_id.empty() ? item.title_id : item.content_id; }

const char* category_name(Category c) {
    if (c == Category::Games)
        if (const char* games = content::backend().strings().games_tab) return games;
    return kCategories[(int)c].name;
}

const char* category_file(Category c) { return kCategories[(int)c].file; }
const char* category_config_key(Category c) { return detail::kConfigSpelling[(int)c]; }
const char* category_key(Category c) { return kCategories[(int)c].key; }
const char* category_pkgi_file(Category c) { return kCategories[(int)c].pkgi; }

static const std::vector<std::string> kHomebrewGroups{N_("All"), N_("Utilities"), N_("Media"), N_("Emulators"), N_("Games"), N_("Other")};

const std::vector<std::string>& homebrew_categories() { return kHomebrewGroups; }

std::string region_label(const std::string& region) {
    const std::string r = lib::lower(lib::trim(region));
    if (r == "usa" || r == "us") return "USA";
    if (r == "eur" || r == "eu" || r == "europe") return "EUR";
    if (r == "jap" || r == "jp" || r == "jpn" || r == "japan") return "JAP";
    if (r == "asia" || r == "as" || r == "asa" || r == "hk" || r == "kor" || r == "kr") return "ASIA";
    if (r == "all" || r == "int") return "ALL";
    return "???";
}

namespace {

bool has_word(const std::string& text, const char* word) {
    const std::string t = lib::lower(text), w = word;
    for (size_t at = t.find(w); at != std::string::npos; at = t.find(w, at + 1)) {
        const bool left = at == 0 || !isalnum((unsigned char)t[at - 1]);
        const size_t end = at + w.size();
        const bool right = end >= t.size() || !isalnum((unsigned char)t[end]);
        if (left && right) return true;
    }
    return false;
}

bool sony_title_id(const std::string& id) {
    if (id.size() != 9) return false;
    const bool np = id[0] == 'N' && id[1] == 'P';
    const bool disc = (id[0] == 'B' || id[0] == 'U') && (id[1] == 'L' || id[1] == 'C');
    if (!np && !disc) return false;
    for (int i = 2; i < 4; ++i)
        if (!isupper((unsigned char)id[i])) return false;
    for (int i = 4; i < 9; ++i)
        if (!isdigit((unsigned char)id[i])) return false;
    return true;
}

}

bool is_app(const Item& item) {
    const std::string& id = item.title_id;
    if (id.size() == 9 && !sony_title_id(id)) {
        bool plain = true;
        for (char ch : id) plain = plain && (isupper((unsigned char)ch) || isdigit((unsigned char)ch));
        if (plain) return true;
    }
    if (sony_title_id(id) && id[0] == 'N' && (id[3] == 'P' || id[3] == 'O')) return true;
    static const char* const kApps[] = {
        "youtube", "netflix", "hulu", "amazon instant video", "amazon video", "plex", "crunchyroll", "vudu",
        "spotify", "vidzone", "mubi", "lovefilm", "iplayer", "qello", "twitch", "tunein", "iheartradio",
        "red bull tv", "mlb.tv", "nfl sunday ticket", "yupptv", "gaiam tv", "video unlimited", "music unlimited",
        "headset companion app", "joysound", "webman", "brewstore"};
    for (const char* name : kApps)
        if (has_word(item.name, name)) return true;
    return false;
}

std::string version_key(const std::string& name) {
    std::string key;
    int depth = 0;
    for (size_t i = 0; i < name.size(); ++i) {
        const unsigned char ch = (unsigned char)name[i];
        if (ch == '(' || ch == '[') ++depth;
        else if ((ch == ')' || ch == ']') && depth > 0) --depth;
        else if (depth == 0 && isalnum(ch)) key += (char)tolower(ch);
    }
    return key;
}

ListDiff diff_lists(const std::vector<Item>& before, const std::vector<Item>& after) {
    auto key = [](const Item& it) { return it.content_id.empty() ? "u|" + it.url : "c|" + it.content_id; };
    auto fingerprint = [](const Item& it) {
        lib::Sha256 h;
        for (const std::string* f : {&it.name, &it.url, &it.rap, &it.region, &it.version, &it.title_id}) {
            h.update(f->data(), f->size());
            h.update("\n", 1);
        }
        h.update(&it.size, sizeof it.size);
        return h.hex();
    };
    std::unordered_map<std::string, std::string> old;
    for (const Item& it : before) old[key(it)] = fingerprint(it);
    ListDiff d;
    std::unordered_map<std::string, bool> seen;
    for (const Item& it : after) {
        const std::string k = key(it);
        if (seen.count(k)) continue;
        seen[k] = true;
        auto found = old.find(k);
        if (found == old.end()) ++d.added;
        else if (found->second != fingerprint(it)) ++d.changed;
        else ++d.same;
    }
    for (const auto& entry : old)
        if (!seen.count(entry.first)) ++d.removed;
    return d;
}

void group_versions(std::vector<Item>& items) {
    const int n = (int)items.size();
    for (Item& it : items) {
        if (it.has_details()) it.edit_details().versions.clear();
        it.other_version = false;
    }
    std::vector<int> parent(n);
    for (int i = 0; i < n; ++i) parent[i] = i;
    auto root = [&](int i) {
        while (parent[i] != i) {
            parent[i] = parent[parent[i]];
            i = parent[i];
        }
        return i;
    };
    std::unordered_map<std::string, int> first;
    auto link = [&](const std::string& key, int i) {
        auto [at, fresh] = first.emplace(key, i);
        if (!fresh) parent[root(i)] = root(at->second);
    };
    for (int i = 0; i < n; ++i) {
        const Item& it = items[i];
        const std::string name = version_key(it.name);
        if (!name.empty()) link("n|" + region_label(it.region) + "|" + name, i);
        if (it.content_id.size() > 7) link("c|" + it.content_id, i);
    }
    std::unordered_map<int, std::vector<int>> groups;
    for (int i = 0; i < n; ++i) groups[root(i)].push_back(i);
    auto better = [&](int a, int b) {
        const bool ta = lib::icontains(items[a].name, "trial"), tb = lib::icontains(items[b].name, "trial");
        if (ta != tb) return !ta;
        if (items[a].release != items[b].release) return items[a].release > items[b].release;
        if (items[a].size != items[b].size) return items[a].size > items[b].size;
        return a < b;
    };
    for (auto& group : groups) {
        auto& members = group.second;
        if (members.size() < 2) continue;
        int shown = members[0];
        for (int m : members)
            if (better(m, shown)) shown = m;
        for (int m : members) {
            if (m == shown) continue;
            items[m].other_version = true;
            items[shown].edit_details().versions.push_back(m);
        }
    }
}

namespace {

size_t heap_block(size_t n) { return n == 0 ? 0 : std::max<size_t>(32, (n + 8 + 15) & ~(size_t)15); }

size_t string_heap(const std::string& s, size_t in_place) {
    return s.capacity() > in_place ? heap_block(s.capacity() + 1) : 0;
}

}

size_t item_heap_bytes(const Item& it) {
    const size_t sso = std::string().capacity();
    size_t n = 0;
    for (const std::string* s : {&it.url, &it.title_id, &it.region, &it.name, &it.version, &it.release, &it.min_fw,
                                 &it.cover_url, &it.content_id, &it.rap})
        n += string_heap(*s, sso);
    if (!it.has_details()) return n;
    const ItemDetails& d = it.details();
    n += heap_block(sizeof(ItemDetails));
    for (const std::string* s : {&d.release_date, &d.description, &d.developer, &d.publisher, &d.genres, &d.players,
                                 &d.languages, &d.rating, &d.release_date_scope, &d.metadata_source,
                                 &d.latest_release_date, &d.rap_url, &d.homebrew_category, &d.github_repo,
                                 &d.github_asset, &d.sha256, &d.package_version})
        n += string_heap(*s, sso);
    for (const auto* list : {&d.screenshots, &d.artwork}) {
        n += heap_block(list->capacity() * sizeof(std::string));
        for (const std::string& s : *list) n += string_heap(s, sso);
    }
    n += heap_block(d.versions.capacity() * sizeof(int));
    return n;
}

namespace {

constexpr Category kLoadOrder[] = {Category::Games,   Category::Homebrew, Category::PS1,       Category::PS2,
                                   Category::PSP,     Category::Apps,     Category::Updates,   Category::DLC,
                                   Category::Demos,   Category::Emulators, Category::Themes,   Category::Avatars,
                                   Category::Tools,   Category::Other};
static_assert(sizeof kLoadOrder / sizeof kLoadOrder[0] == (size_t)Category::Count, "every category loads once");
constexpr size_t kLargestShrinkBytes = 4 * 1024 * 1024;

size_t list_bytes(const std::vector<Item>& items) {
    size_t n = heap_block(items.capacity() * sizeof(Item));
    for (const Item& item : items) n += item_heap_bytes(item);
    return n;
}

void merge_source(std::vector<Item>& items, std::vector<Item>& incoming, bool& titles_left_out) {
    if (items.empty()) {
        items.swap(incoming);
        return;
    }
    if (incoming.empty()) return;
    {
        std::unordered_multimap<std::string_view, const Item*> seen;
        for (const auto& item : items) {
            seen.emplace(item.url, &item);
            if (!item.content_id.empty()) seen.emplace(item.content_id, &item);
        }
        auto duplicate = [&](const Item& item, const std::string& key) {
            if (key.empty()) return false;
            const auto range = seen.equal_range(key);
            for (auto it = range.first; it != range.second; ++it) {
                const auto& prior = *it->second;
                if (prior.region != item.region || prior.version != item.version ||
                    prior.details().package_version != item.details().package_version ||
                    (!prior.details().sha256.empty() && !item.details().sha256.empty() &&
                     prior.details().sha256 != item.details().sha256)) continue;
                if (prior.url == item.url) return true;
                if (prior.content_id == item.content_id && prior.release == item.release &&
                    (!prior.size || !item.size || prior.size == item.size)) return true;
            }
            return false;
        };
        incoming.erase(std::remove_if(incoming.begin(), incoming.end(), [&](const Item& item) {
            return duplicate(item, item.url) || duplicate(item, item.content_id);
        }), incoming.end());
    }
    if (incoming.size() > kMaxListTitles - items.size()) {
        incoming.resize(kMaxListTitles - items.size());
        titles_left_out = true;
    }
    items.reserve(items.size() + incoming.size());
    items.insert(items.end(), std::make_move_iterator(incoming.begin()), std::make_move_iterator(incoming.end()));
}

}

bool region_shown(const Config& config, const std::string& region) {
    const bool label = region == "USA" || region == "EUR" || region == "JAP" || region == "ASIA" ||
                       region == "ALL" || region == "???";
    std::string converted;
    const std::string& r = label ? region : (converted = region_label(region));
    auto has = [&](const char* name) {
        return std::find(config.regions.begin(), config.regions.end(), std::string(name)) != config.regions.end();
    };
    if (r == "USA") return has("USA");
    if (r == "EUR") return has("Europe");
    if (r == "JAP") return has("Japan");
    if (r == "ASIA") return has("Asia");
    return true;
}

Catalog::Catalog() {
    static std::atomic<uint64_t> next{0};
    generation_ = ++next;
}

void Catalog::load(bool refresh) {
    if (!lib::ran_out_of_memory([&] { load_lists(refresh); })) return;
    for (auto& category : items_) std::vector<Item>().swap(category);
    memory_bytes_ = 0;
    out_of_memory_ = true;
    problems_.push_back(N_("Not enough memory to load the lists"));
    loaded_ = true;
    LOG("catalog: not enough memory to load the lists (%s)", pal::system().memory_report().c_str());
}

void Catalog::load_category(Category c) {
    const auto dir = lib::join_path(pal::storage().data_root(), "ContentJSONs");
    const auto file = lib::join_path(dir, category_file(c));
    const auto folder = lib::join_path(dir, category_key(c));
    std::vector<lib::DirEntry> entries;
    lib::list_dir(folder, entries, false);
    std::vector<std::string> files;
    for (const auto& entry : entries) {
        if (entry.is_dir || entry.name.empty() || entry.name[0] == '.') continue;
        const auto name = lib::lower(entry.name);
        if (lib::ends_with(name, ".json") || lib::ends_with(name, ".tsv") ||
            lib::ends_with(name, ".csv") || lib::ends_with(name, ".txt")) files.push_back(entry.name);
    }
    std::sort(files.begin(), files.end());
    const auto sources = config_.sources(c);
    const std::string label = lib::T(category_name(c));
    auto& items = items_[(int)c];
    const size_t budget = list_room_bytes_;
    auto append = [&](const std::string& url, const std::string& path, bool primary, const std::string& name) {
        if (budget != SIZE_MAX) {
            const auto used = list_bytes(items);
            list_room_bytes_ = used < budget && budget - used >= sizeof(Item) ? budget - used : 0;
        }
        if (lib::ran_out_of_memory([&] {
                std::vector<Item> incoming;
                load_source(c, url, path, primary, name, incoming);
                merge_source(items, incoming, titles_left_out_);
            })) {
            out_of_memory_ = true;
            titles_left_out_ = true;
            problems_.push_back(name + ": not enough memory to load this list");
        }
    };
    if (sources.empty()) append("", file, true, label);
    for (size_t i = 0; i < sources.size(); ++i) {
        if (!sources[i].enabled) continue;
        const auto name = sources.size() == 1 ? label : label + " #" + std::to_string(i + 1);
        append(sources[i].url, file, i == 0, name);
    }
    for (const auto& name : files) append("", lib::join_path(folder, name), false, name);
}

void Catalog::load_lists(bool refresh) {
    refresh_ = refresh;
    load_config();
    if (config_.download_to_usb) resolve_download_destination(config_, connected_usb_drives());
    content::backend().first_start(config_, [this] { save_config(); });
    const uint64_t lists_started = pal::clock().now_ms();
    const uint64_t budget = pal::limits().catalog_budget_bytes;
    for (const Category c : kLoadOrder) {
        const int i = (int)c;
        list_room_bytes_ = !budget ? SIZE_MAX : memory_bytes_ < budget ? (size_t)(budget - memory_bytes_) : 0;
        if (list_room_bytes_ < sizeof(Item)) list_room_bytes_ = 0;
        const bool ran_out = lib::ran_out_of_memory([&] { load_category(c); });
        if (lists_done_) ++*lists_done_;
        if (!ran_out) {
            memory_bytes_ += list_bytes(items_[i]);
            continue;
        }
        std::vector<Item>().swap(items_[i]);
        out_of_memory_ = true;
        problems_.push_back(std::string(category_name(c)) + ": not enough memory to load this list");
        LOG("catalog: %s: not enough memory; the list was left out (%s)", category_name(c),
            pal::system().memory_report().c_str());
    }
    LOG("catalog: lists read in %llu ms", (unsigned long long)(pal::clock().now_ms() - lists_started));
    {
        std::vector<Item>& games = items_[(int)Category::Games];
        std::vector<Item>& other = items_[(int)Category::Other];
        if (!other.empty()) {
            const size_t wanted = games.size() + other.size();
            if (wanted <= games.capacity() || (lib::block_fits(wanted * sizeof(Item)) &&
                                                !lib::ran_out_of_memory([&] { games.reserve(wanted); }))) {
                for (Item& item : other) {
                    item.category = Category::Games;
                    games.push_back(std::move(item));
                }
                LOG("catalog: %zu titles of the Other list joined the games", other.size());
            } else {
                LOG("catalog: no room to add the %zu titles of the Other list to the games", other.size());
            }
            std::vector<Item>().swap(other);
        }
        size_t moved[(int)Category::Count] = {};
        for (Item& item : games) {
            item.category = content::backend().classify_game(item);
            if (item.category != Category::Games) ++moved[(int)item.category];
        }
        bool stays[(int)Category::Count] = {};
        for (int i = 0; i < (int)Category::Count; ++i) {
            const size_t wanted = items_[i].size() + moved[i];
            if (!moved[i] || wanted <= items_[i].capacity()) continue;
            if (lib::block_fits(wanted * sizeof(Item)) && !lib::ran_out_of_memory([&] { items_[i].reserve(wanted); }))
                continue;
            stays[i] = true;
            LOG("catalog: games split: no room to move %zu titles to %s; they stay with the PS3 games", moved[i],
                category_name((Category)i));
            moved[i] = 0;
        }
        for (Item& item : games)
            if (stays[(int)item.category]) item.category = Category::Games;
        size_t kept = 0;
        for (size_t at = 0; at < games.size(); ++at) {
            Item& item = games[at];
            if (item.category != Category::Games) {
                items_[(int)item.category].push_back(std::move(item));
                continue;
            }
            if (kept != at) games[kept] = std::move(item);
            ++kept;
        }
        games.erase(games.begin() + (std::ptrdiff_t)kept, games.end());
        LOG("catalog: games split: %zu PS3, %zu PS2, %zu PS1, %zu PSP, %zu demos, %zu apps", games.size(),
            moved[(int)Category::PS2], moved[(int)Category::PS1], moved[(int)Category::PSP],
            moved[(int)Category::Demos], moved[(int)Category::Apps]);
    }
    {
        size_t hidden = 0;
        for (Category c : {Category::Games, Category::PS1, Category::PS2, Category::PSP, Category::Demos,
                           Category::Apps}) {
            group_versions(items_[(int)c]);
            for (const Item& it : items_[(int)c]) hidden += it.other_version;
        }
        LOG("catalog: %zu duplicate listings shown as versions of another", hidden);
    }
    if (content::backend().caps().github_releases) resolve_latest_releases();
    mark_shared_title_ids();
    index_region_twins(items_, (size_t)Category::Count);
    {
        const uint64_t ratings_started = pal::clock().now_ms();
        const std::vector<RatingRow> rows = load_ratings_file();
        size_t rated = 0;
        if (!rows.empty())
            for (auto& category : items_)
                for (auto& item : category)
                    if (const Score* s = find_rating(rows, item.title_id)) {
                        item.score = *s;
                        ++rated;
                    }
        if (!rows.empty())
            LOG("ratings: %zu titles of the lists have scores (%llu ms)", rated,
                (unsigned long long)(pal::clock().now_ms() - ratings_started));
    }
    std::string metadata;
    lib::Json local_metadata;
    if (lib::read_file(lib::join_path(pal::storage().data_root(), "metadata.json"), metadata, 4 * 1024 * 1024)) {
        bool ok = false;
        const lib::Json root = lib::Json::parse(metadata, &ok);
        if (!ok || !root.is_object()) problems_.push_back("metadata.json: not a JSON object");
        else {
            for (auto& category : items_) for (auto& item : category)
                apply_metadata(item, root[item.title_id]);
            local_metadata = root;
        }
    }
    set_local_metadata(local_metadata);
    for (auto& category : items_)
        if (category.capacity() - category.size() > category.size() / 8 + 64 &&
            category.size() * sizeof(Item) <= kLargestShrinkBytes && lib::block_fits(category.size() * sizeof(Item)))
            category.shrink_to_fit();
    {
        size_t titles = 0, in_lists = 0, on_heap = 0;
        for (const auto& category : items_) {
            titles += category.size();
            in_lists += heap_block(category.capacity() * sizeof(Item));
            for (const auto& item : category) on_heap += item_heap_bytes(item);
        }
        memory_bytes_ = in_lists + on_heap;
        LOG("catalog: memory: %zu titles take about %zu KB (Item %zu bytes; %zu KB in the lists, %zu KB on the heap)",
            titles, (in_lists + on_heap) / 1024, sizeof(Item), in_lists / 1024, on_heap / 1024);
    }
    if (!lib::file_exists(lib::join_path(pal::storage().data_root(), "config.json"))) save_config();
    loaded_ = true;
}

size_t Catalog::total() const {
    size_t n = 0;
    for (const auto& v : items_) n += v.size();
    return n;
}

void Catalog::update_game_metadata(const std::string& key, const lib::Json& fields) {
    for (auto& category : items_) for (auto& item : category)
        if (metadata_key(item) == key) apply_game_metadata(item, fields);
}

}
