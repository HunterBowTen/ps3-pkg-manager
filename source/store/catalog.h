#pragma once
#include <stdint.h>

#include <atomic>
#include <memory>
#include <map>
#include <string>
#include <vector>

#include "core/i18n.h"
#include "core/json.h"
#include "net/http.h"
#include "store/ratings.h"

namespace store {

enum class Category { PS1, PS2, PSP, Games, Apps, Updates, DLC, Demos, Homebrew, Emulators, Themes, Avatars, Tools, Other, Count };

const char* category_name(Category c);
const char* category_file(Category c);
const char* category_key(Category c);
const char* category_pkgi_file(Category c);
// The category's key under PREFERENCES.CONTENT_URLS in config.json ("games", "PS1", "DLC", ...).
const char* category_config_key(Category c);

struct ItemDetails {
    std::string release_date, description, developer, publisher, genres, players, languages, rating;
    std::string release_date_scope, metadata_source;
    std::string latest_release_date;
    std::string rap_url;
    std::vector<std::string> screenshots, artwork;
    std::string homebrew_category = N_("Other");
    std::string github_repo;
    std::string github_asset;
    std::string sha256;
    std::string package_version;
    bool console_only = false;
    bool featured = false;
    bool shared_title_id = false;
    int new_rank = 0, month_rank = 0;
    uint32_t downloads = 0;
    std::vector<int> versions;
};

uint64_t homebrew_popularity(const ItemDetails& d);

class ItemDetailsBox {
public:
    ItemDetailsBox() = default;
    ItemDetailsBox(const ItemDetailsBox& o) : p_(o.p_ ? std::make_unique<ItemDetails>(*o.p_) : nullptr) {}
    ItemDetailsBox(ItemDetailsBox&&) noexcept = default;
    ItemDetailsBox& operator=(const ItemDetailsBox& o) {
        if (this != &o) p_ = o.p_ ? std::make_unique<ItemDetails>(*o.p_) : nullptr;
        return *this;
    }
    ItemDetailsBox& operator=(ItemDetailsBox&&) noexcept = default;
    const ItemDetails* get() const { return p_.get(); }
    ItemDetails& make() {
        if (!p_) p_ = std::make_unique<ItemDetails>();
        return *p_;
    }

private:
    std::unique_ptr<ItemDetails> p_;
};

struct Item {
    std::string url;
    std::string title_id, region, name, version, release, min_fw, cover_url;
    std::string content_id;
    std::string rap;
    uint64_t size = 0;
    Score score;
    Category category = Category::Games;
    bool size_exact = true;
    bool metadata_checked = false;
    bool other_version = false;

    const ItemDetails& details() const;
    ItemDetails& edit_details() { return details_.make(); }
    bool has_details() const { return details_.get() != nullptr; }

private:
    ItemDetailsBox details_;
};

std::string console_download_path();
std::vector<std::string> connected_usb_drives();
const std::vector<std::string>& homebrew_categories();

enum class InstalledFilter { Any, Installed, NotInstalled };

constexpr int kDefaultIdleDimMinutes = 10;
constexpr int kIdleDimChoices[] = {0, 2, 5, 10, 30};
int idle_dim_choice(int minutes);
int next_idle_dim(int minutes, int step);

struct ContentSource {
    std::string url;
    bool enabled = true;
};

struct Config {
    std::string download_path;
    bool download_to_usb = false;
    bool delete_pkg_after_install = true;
    bool send_to_xmb_when_downloaded = true;
    bool debug_log = false;
    std::string theme = "ps3";
    bool theme_chosen = false;
    std::map<std::string, int> palettes;
    int grid_columns = 5;
    std::string start_tab;
    std::string language = "en";
    std::string background = "plain";
    std::string diagnostics = "off";
    bool sound_effects = true;
    std::string music = "off";
    int music_volume = 30;
    int idle_dim_minutes = kDefaultIdleDimMinutes;
    std::string app_icon = "gamepad-box";
    std::string homebrew_category = N_("All");
    std::string sort = "name";
    bool ascending = true;
    ScoreFilter score_filter;
    bool score_chips = true;
    InstalledFilter installed_filter = InstalledFilter::Any;
    std::vector<std::string> regions{N_("Asia"), N_("Europe"), N_("Japan"), N_("USA")};
    bool regions_chosen = false;
    bool sort_chosen = false;
    std::string content_urls[(int)Category::Count];
    std::vector<ContentSource> additional_sources[(int)Category::Count];
    bool primary_disabled[(int)Category::Count] = {};
    std::vector<ContentSource> sources(Category category) const;
    void set_sources(Category category, const std::vector<ContentSource>& sources);
    bool homebrew_catalog_offered = false;
    using HttpHeader = lib::ScopedHeader;
    std::vector<HttpHeader> http_headers;
};

std::vector<Config::HttpHeader> parse_http_headers(const lib::Json& preferences, std::vector<std::string>* problems);
std::vector<std::pair<std::string, std::string>> request_headers(const Config& config, const std::string& url);
std::vector<std::pair<std::string, std::string>> request_headers(const std::string& url);
std::vector<Config::HttpHeader> configured_headers();

bool resolve_download_destination(Config& config, const std::vector<std::string>& drives);

class Catalog {
public:
    Catalog();
    uint64_t generation() const { return generation_; }
    void load(bool refresh = false);
    void read_settings() { load_config(); }
    bool loaded() const { return loaded_; }
    bool out_of_memory() const { return out_of_memory_; }
    bool titles_left_out() const { return titles_left_out_; }
    size_t memory_bytes() const { return memory_bytes_; }
    const std::vector<Item>& items(Category c) const { return items_[(int)c]; }
    size_t total() const;
    const std::vector<std::string>& problems() const { return problems_; }
    const std::vector<std::string>& refresh_notes() const { return refresh_notes_; }
    bool refresh_changed() const { return !refresh_changes_.empty(); }
    const std::vector<std::string>& refresh_changes() const { return refresh_changes_; }

    void report_progress(std::shared_ptr<std::atomic<int>> lists_done) { lists_done_ = std::move(lists_done); }

    Config& config() { return config_; }
    void save_config();
    void update_game_metadata(const std::string& key, const lib::Json& fields);

private:
    void load_config();
    void resolve_latest_releases();
    void mark_shared_title_ids();
    void load_lists(bool refresh);
    void load_category(Category c);
    void load_source(Category c, const std::string& url, const std::string& file, bool primary,
                     const std::string& label, std::vector<Item>& out);

    uint64_t generation_ = 0;
    bool loaded_ = false;
    bool out_of_memory_ = false;
    bool titles_left_out_ = false;
    size_t list_room_bytes_ = SIZE_MAX;
    size_t memory_bytes_ = 0;
    bool refresh_ = false;
    bool sync_offline_ = false;
    std::vector<std::string> refresh_notes_, refresh_changes_;
    Config config_;
    lib::Json config_json_;
    std::vector<Item> items_[(int)Category::Count];
    std::vector<std::string> problems_;
    std::shared_ptr<std::atomic<int>> lists_done_;
};

std::shared_ptr<Catalog> catalog();
void set_catalog(std::shared_ptr<Catalog> c);

constexpr const char* kSourcesFile = "pkg-manager-sources.json";
int import_content_urls(const std::string& text, Config& config, std::string& problem);
bool offer_homebrew_catalog(Config& config);

constexpr size_t kMaxListTitles = 100000;
constexpr uint64_t kMaxListBytes = 16ull * 1024 * 1024;
struct ListRoom;
bool parse_content(const std::string& json, Category c, std::vector<Item>& out, std::string& problem,
                   ListRoom* room = nullptr);
std::string game_date(const std::string& value);
void apply_metadata(Item& item, const lib::Json& fields);
std::string metadata_key(const Item& item);

std::string region_label(const std::string& region);
bool region_shown(const Config& config, const std::string& region);
std::string default_region(const std::string& language, int utc_offset_seconds);

bool is_app(const Item& item);
std::string version_key(const std::string& name);
struct ListDiff {
    size_t added = 0, changed = 0, removed = 0, same = 0;
};
ListDiff diff_lists(const std::vector<Item>& before, const std::vector<Item>& after);
void group_versions(std::vector<Item>& items);
size_t item_heap_bytes(const Item& item);

struct ListRoom {
    size_t bytes = SIZE_MAX;
    size_t used = 0;
    size_t left_out = 0;
    bool full() const { return bytes != SIZE_MAX && used >= bytes; }
    void take(const Item& item) { used += item_heap_bytes(item); }
    size_t left() const { return bytes == SIZE_MAX ? SIZE_MAX : bytes > used ? bytes - used : 0; }
};

}
