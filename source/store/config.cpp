#include "store/catalog.h"
#include "store/endpoints.h"

#include "core/audio.h"
#include "core/i18n.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <algorithm>
#include <string>
#include <vector>

#include "content/api/backend.h"
#include "core/fs.h"
#include "core/log.h"
#include "core/text.h"
#include "core/usb_ext.h"
#include "net/http.h"
#include "net/url.h"
#include "pal/services.h"
#include "store/catalog_detail.h"
#include "store/metadata.h"

namespace store {

using detail::kCategories;
using detail::kConfigSpelling;
using detail::proper_url;

int idle_dim_choice(int minutes) {
    for (int choice : kIdleDimChoices)
        if (choice == minutes) return minutes;
    return kDefaultIdleDimMinutes;
}

int next_idle_dim(int minutes, int step) {
    constexpr int n = (int)(sizeof kIdleDimChoices / sizeof kIdleDimChoices[0]);
    int at = 0;
    for (int i = 0; i < n; ++i)
        if (kIdleDimChoices[i] == idle_dim_choice(minutes)) at = i;
    return kIdleDimChoices[((at + (step < 0 ? -1 : 1)) % n + n) % n];
}

namespace {

constexpr const char* kOwnKey = "PKGMANAGER";

bool header_token(const std::string& name) {
    if (name.empty() || name.size() > 256) return false;
    for (unsigned char c : name) {
        if (isalnum(c)) continue;
        if (!strchr("!#$%&'*+-.^_`|~", c) || c == 0) return false;
    }
    return true;
}

bool reserved_header(const std::string& name) {
    for (const char* own : {"Host", "Range", "If-Range", "Content-Length", "Transfer-Encoding", "Connection",
                            "Accept-Encoding", "Expect", "Upgrade", "TE", "Trailer"})
        if (lib::iequals(name, own)) return true;
    return false;
}

std::string header_host(const std::string& text) {
    std::string host = lib::lower(lib::trim(text));
    const size_t scheme = host.find("://");
    if (scheme != std::string::npos) host = host.substr(scheme + 3);
    const size_t path = host.find_first_of("/?#");
    if (path != std::string::npos) host.resize(path);
    const size_t at = host.rfind('@');
    if (at != std::string::npos) host = host.substr(at + 1);
    while (!host.empty() && host.back() == '.') host.pop_back();
    if (host.empty() || host.size() > 255) return "";
    for (unsigned char c : host)
        if (c <= 0x20 || c == 0x7F) return "";
    return host;
}

void read_header_object(const lib::Json& headers, const std::string& host, const std::string& where,
                        std::vector<Config::HttpHeader>& out, std::vector<std::string>* problems) {
    const auto skip = [&](const std::string& name, const char* why) {
        const std::string text = "config.json: " + where + " header \"" + name.substr(0, 64) + "\" skipped: " + why;
        if (problems) problems->push_back(text);
    };
    for (const auto& [name, value] : headers.members()) {
        if (!header_token(name)) { skip(name, "not a valid header name"); continue; }
        if (reserved_header(name)) { skip(name, "PKG Manager sets this header itself"); continue; }
        if (value.type() != lib::Json::Type::String) { skip(name, "its value must be text in quotes"); continue; }
        const std::string text = lib::trim(value.str());
        if (text.empty()) { skip(name, "no value"); continue; }
        bool clean = text.size() <= 8192;
        for (unsigned char c : text)
            if ((c < 0x20 && c != '\t') || c == 0x7F) clean = false;
        if (!clean) { skip(name, "the value holds a line break or another control character"); continue; }
        out.push_back({host, name, text});
    }
}

}

std::vector<Config::HttpHeader> parse_http_headers(const lib::Json& prefs, std::vector<std::string>* problems) {
    std::vector<Config::HttpHeader> out;
    const auto wrong_type = [&](const char* key) {
        const std::string text = std::string("config.json: PREFERENCES.") + key + " is not an object ({ \"Name\": \"Value\" }); ignored";
        if (problems) problems->push_back(text);
    };
    const lib::Json& all = prefs["HTTP_HEADERS"];
    if (all.is_object()) read_header_object(all, "", "HTTP_HEADERS", out, problems);
    else if (!all.is_null()) wrong_type("HTTP_HEADERS");
    const lib::Json& by_host = prefs["HTTP_HEADERS_BY_HOST"];
    if (by_host.is_object()) {
        for (const auto& [key, headers] : by_host.members()) {
            const std::string host = header_host(key);
            const std::string where = "HTTP_HEADERS_BY_HOST \"" + key.substr(0, 64) + "\"";
            if (host.empty() || !headers.is_object()) {
                const std::string text = "config.json: " + where +
                                         (host.empty() ? " skipped: not a host name" : " skipped: not an object of headers");
                if (problems) problems->push_back(text);
                continue;
            }
            read_header_object(headers, host, where, out, problems);
        }
    } else if (!by_host.is_null()) {
        wrong_type("HTTP_HEADERS_BY_HOST");
    }
    return out;
}

std::vector<std::pair<std::string, std::string>> request_headers(const Config& config, const std::string& url) {
    return lib::headers_for_url(config.http_headers, url);
}

std::vector<std::pair<std::string, std::string>> request_headers(const std::string& url) {
    const std::shared_ptr<Catalog> c = catalog();
    return c ? request_headers(c->config(), url) : std::vector<std::pair<std::string, std::string>>{};
}

std::vector<Config::HttpHeader> configured_headers() {
    const std::shared_ptr<Catalog> c = catalog();
    return c ? c->config().http_headers : std::vector<Config::HttpHeader>{};
}

std::string default_region(const std::string& language, int utc_offset_seconds) {
    if (language == "ja") return "Japan";
    const int minutes = utc_offset_seconds / 60;
    if (minutes <= -150) return "USA";
    if (minutes < 5 * 60) return "Europe";
    if (minutes >= 9 * 60 + 30) return "Europe";
    return "Asia";
}


static std::string system_interface_language() {
    const std::string lang = lib::supported_language(pal::system().locale().language);
    return lang.empty() ? "en" : lang;
}

std::vector<ContentSource> Config::sources(Category category) const {
    const int i = (int)category;
    std::vector<ContentSource> result;
    if (!content_urls[i].empty()) result.push_back({content_urls[i], !primary_disabled[i]});
    result.insert(result.end(), additional_sources[i].begin(), additional_sources[i].end());
    return result;
}

void Config::set_sources(Category category, const std::vector<ContentSource>& sources) {
    const int i = (int)category;
    content_urls[i].clear();
    primary_disabled[i] = false;
    auto& extra = additional_sources[i];
    extra.clear();
    for (const auto& source : sources) {
        const auto url = proper_url(source.url);
        if (url.empty() || url == content_urls[i]) continue;
        if (content_urls[i].empty()) {
            content_urls[i] = url;
            primary_disabled[i] = !source.enabled;
        } else if (std::none_of(extra.begin(), extra.end(), [&](const ContentSource& s) { return s.url == url; })) {
            extra.push_back({url, source.enabled});
        }
    }
}

static std::vector<ContentSource> read_sources(const lib::Json& value, const lib::Json& prefs, int i) {
    const char* key = kConfigSpelling[i];
    std::vector<ContentSource> result;
    auto append = [&](const lib::Json& entry) {
        const auto url = proper_url(entry.str());
        if (lib::is_web_url(url)) result.push_back({url});
    };
    if (value.is_array()) {
        for (const auto& entry : value.items()) append(entry);
    } else {
        append(value);
        for (const auto& entry : prefs["ADDITIONAL_CONTENT_URLS"][key].items()) append(entry);
    }
    for (const auto& disabled : prefs["DISABLED_CONTENT_URLS"][key].items())
        for (auto& source : result)
            if (source.url == disabled.str()) source.enabled = false;
    return result;
}

void Catalog::load_config() {
    config_.language = system_interface_language();
    config_.download_path = console_download_path();
    config_.download_to_usb = false;
    const std::string path = lib::join_path(pal::storage().data_root(), "config.json");
    std::string text;
    if (!lib::read_file(path, text)) {
        LOG("catalog: no config.json; using standalone defaults");
        config_json_ = lib::Json::object();
    } else {
        bool ok = false;
        config_json_ = lib::Json::parse(text, &ok);
        if (!ok || !config_json_.is_object()) {
            problems_.push_back("config.json: not valid JSON, using defaults");
            config_json_ = lib::Json::object();
        }
    }
    const lib::Json& filtering = config_json_["FILTERING"];
    const lib::Json& prefs = config_json_["PREFERENCES"];
    const lib::Json& dl = prefs["DOWNLOADS"];
    const std::string path_value = lib::trim(dl["downloadPath"].str());
    for (const std::string& slot : pal::storage().removable_roots())
        if (path_value == slot || path_value == slot + "/") config_.download_path = slot + "/";
    config_.download_to_usb = dl["downloadToUsb"].boolean(config_.download_path != console_download_path());
    if (config_.download_to_usb && config_.download_path == console_download_path()) config_.download_path.clear();
    if (!config_.download_to_usb) config_.download_path = console_download_path();
    config_.delete_pkg_after_install = dl["deletePkgAfterInstall"].boolean(true);
    config_.send_to_xmb_when_downloaded = dl["sendToXmbWhenDownloaded"].boolean(true);
    const std::string sort = lib::lower(filtering["SORT"]["type"].str());
    if (sort == "size" || sort == "region" || sort == "name" || sort == "titleid") config_.sort = sort;
    config_.ascending = filtering["SORT"]["ascending"].boolean(true);
    {
        const lib::Json& plus = config_json_[kOwnKey];
        const std::string score_sort_name = plus["sort"].str();
        if (score_sort(score_sort_name) != ScoreSort::None) {
            config_.sort = score_sort_name;
            config_.ascending = plus["ascending"].boolean(false);
        }
        const lib::Json& f = plus["scoreFilter"];
        auto clamp_score = [](int64_t v) { return (int)std::max<int64_t>(0, std::min<int64_t>(100, v)); };
        const int64_t older = std::max(f["minCritic"].integer(0), f["minUser"].integer(0));
        config_.score_filter.min_score = clamp_score(f["minScore"].integer(older));
        config_.score_filter.genre = genre_bit(f["genre"].str());
        config_.score_filter.only_rated = f["onlyRated"].boolean(false);
        config_.score_chips = plus["scoreChips"].boolean(true);
        const std::string installed = plus["installedFilter"].str();
        config_.installed_filter = installed == "installed"      ? InstalledFilter::Installed
                                 : installed == "notInstalled"   ? InstalledFilter::NotInstalled
                                 : installed.empty() && plus["onlyInstalled"].boolean(false) ? InstalledFilter::Installed
                                                                 : InstalledFilter::Any;
        config_.sort_chosen = plus["sortChosen"].boolean(false);
        if (!config_.sort_chosen) {
            config_.sort = "popularity";
            config_.ascending = false;
        }
        if (config_.sort == "critic" || config_.sort == "user" || config_.sort == "popularity") config_.ascending = false;
        if (config_.sort == "region" || config_.sort == "titleid") config_.ascending = true;
    }
    if (filtering["REGIONS"].is_array()) {
        config_.regions.clear();
        for (const auto& r : filtering["REGIONS"].items()) config_.regions.push_back(r.str());
    }
    config_.regions_chosen = config_json_[kOwnKey]["regionsChosen"].boolean(false);
    if (!config_.regions_chosen && (!filtering["REGIONS"].is_array() || config_.regions.size() >= 4)) {
        const pal::LocaleInfo locale = pal::system().locale();
        config_.regions = {default_region(locale.language, locale.utc_offset_s)};
        LOG("catalog: showing %s titles (the console's region; Sort & filter shows others)",
            config_.regions[0].c_str());
    }
    const lib::Json& urls = prefs["CONTENT_URLS"];
    for (int i = 0; i < (int)Category::Count; ++i) {
        const auto& value = urls[kConfigSpelling[i]];
        const auto& entry = value.is_array() || !value.str().empty() ? value : urls[kCategories[i].key];
        config_.set_sources((Category)i, read_sources(entry, prefs, i));
    }
    config_.homebrew_catalog_offered = config_json_[kOwnKey]["homebrewCatalogOffered"].boolean(false);
    config_.http_headers = parse_http_headers(prefs, &problems_);
    if (!config_.http_headers.empty()) {
        std::string names;
        for (const auto& h : config_.http_headers)
            names += (names.empty() ? "" : ", ") + (h.host.empty() ? std::string() : h.host + ": ") + h.name;
        LOG("catalog: custom HTTP headers: %s", names.c_str());
    }
    const lib::Json& plus = config_json_[kOwnKey];
    {
        config_.theme_chosen = plus["themeChosen"].boolean(false);
        const std::string theme = config_.theme_chosen ? plus["theme"].str() : std::string();
        const bool known = theme == "obsidian" || theme == "ember" || theme == "tide" || theme == "ps1" ||
                           theme == "ps2" || theme == "ps3" || theme == "psp";
        config_.theme = known ? theme : "ps3";
        const lib::Json& pal = plus["palettes"];
        config_.palettes.clear();
        for (const char* name : {"obsidian", "ember", "tide", "ps1", "ps2", "ps3", "psp"}) {
            const int64_t i = pal[name].integer(0);
            if (i > 0 && i < 16) config_.palettes[name] = (int)i;
        }
        if (config_.theme_chosen && !known) config_.palettes.erase("ps3");
        if (plus["palettesVersion"].integer(1) < 2 && config_.palettes.count("ps3") && config_.palettes["ps3"] == 1)
            config_.palettes.erase("ps3");
        config_.grid_columns = (int)std::max<int64_t>(4, std::min<int64_t>(7, plus["gridColumns"].integer(5)));
        config_.start_tab = plus["startTab"].str();
        const std::string lang = lib::supported_language(plus["language"].str());
        config_.language = lang.empty() ? system_interface_language() : lang;
    }
    {
        const std::string bg = plus["background"].str();
        config_.background = bg == "blur" ? bg : "plain";
    }
    {
        const std::string shown = plus["diagnostics"].str();
        config_.diagnostics = shown == "compact" || shown == "full" ? shown : "off";
    }
    config_.sound_effects = plus["soundEffects"].boolean(true);
    {
        const std::string music = plus["music"].str();
        config_.music = lib::audio::track_name(lib::audio::track_from_name(music));
        config_.music_volume = (int)((std::max<int64_t>(10, std::min<int64_t>(100, plus["musicVolume"].integer(30))) + 5) / 10 * 10);
    }
    config_.idle_dim_minutes = idle_dim_choice((int)plus["dimWhenIdle"].integer(kDefaultIdleDimMinutes));
    {
        const std::string icon = plus["appIcon"].str();
        config_.app_icon = icon.empty() ? std::string("gamepad-box") : icon;
    }
    config_.homebrew_category = "All";
    for (const auto& group : homebrew_categories())
        if (group == plus["homebrewCategory"].str()) config_.homebrew_category = group;
#ifndef PKGM_DEBUG_LOG_DEFAULT
#define PKGM_DEBUG_LOG_DEFAULT 0
#endif
    config_.debug_log = plus["debugLog"].boolean(PKGM_DEBUG_LOG_DEFAULT != 0);
}

void Catalog::save_config() {
    lib::Json root = config_json_.is_object() ? config_json_ : lib::Json::object();
    lib::Json filtering = root["FILTERING"].is_object() ? root["FILTERING"] : lib::Json::object();
    lib::Json sort = filtering["SORT"].is_object() ? filtering["SORT"] : lib::Json::object();
    const bool by_score = score_sort(config_.sort) != ScoreSort::None;
    if (!by_score) {
        sort.set("type", config_.sort == "titleid" ? std::string("titleID") : config_.sort);
        sort.set("ascending", config_.ascending);
    }
    filtering.set("SORT", sort);
    lib::Json regions = lib::Json::array();
    for (const auto& r : config_.regions) regions.push(r);
    filtering.set("REGIONS", regions);
    root.set("FILTERING", filtering);
    lib::Json prefs = root["PREFERENCES"].is_object() ? root["PREFERENCES"] : lib::Json::object();
    lib::Json dl = prefs["DOWNLOADS"].is_object() ? prefs["DOWNLOADS"] : lib::Json::object();
    dl.set("downloadPath", config_.download_path);
    dl.set("downloadToUsb", config_.download_to_usb);
    dl.set("deletePkgAfterInstall", config_.delete_pkg_after_install);
    dl.set("sendToXmbWhenDownloaded", config_.send_to_xmb_when_downloaded);
    prefs.set("DOWNLOADS", dl);
    lib::Json app = prefs["APPLICATION"].is_object() ? prefs["APPLICATION"] : lib::Json::object();
    prefs.set("APPLICATION", app);
    lib::Json urls = lib::Json::object();
    lib::Json extra = lib::Json::object(), disabled = lib::Json::object();
    for (int i = 0; i < (int)Category::Count; ++i) {
        const auto key = kConfigSpelling[i];
        urls.set(key, config_.content_urls[i]);
        lib::Json more = lib::Json::array(), off = lib::Json::array();
        if (config_.primary_disabled[i]) off.push(config_.content_urls[i]);
        for (const auto& source : config_.additional_sources[i]) {
            more.push(source.url);
            if (!source.enabled) off.push(source.url);
        }
        if (more.size()) extra.set(key, more);
        if (off.size()) disabled.set(key, off);
    }
    prefs.erase("ADDITIONAL_CONTENT_URLS");
    prefs.erase("DISABLED_CONTENT_URLS");
    if (extra.size()) prefs.set("ADDITIONAL_CONTENT_URLS", extra);
    if (disabled.size()) prefs.set("DISABLED_CONTENT_URLS", disabled);
    prefs.set("CONTENT_URLS", urls);
    root.set("PREFERENCES", prefs);
    lib::Json plus = root[kOwnKey].is_object() ? root[kOwnKey] : lib::Json::object();
    plus.set("debugLog", config_.debug_log);
    plus.set("homebrewCatalogOffered", config_.homebrew_catalog_offered);
    plus.set("theme", config_.theme);
    plus.set("themeChosen", config_.theme_chosen);
    lib::Json pal = lib::Json::object();
    for (const auto& p : config_.palettes) pal.set(p.first, (int64_t)p.second);
    plus.set("palettes", pal);
    plus.set("palettesVersion", (int64_t)2);
    plus.set("gridColumns", (int64_t)config_.grid_columns);
    plus.set("startTab", config_.start_tab);
    plus.set("language", config_.language);
    plus.set("background", config_.background);
    plus.set("diagnostics", config_.diagnostics);
    plus.set("soundEffects", config_.sound_effects);
    plus.set("music", config_.music);
    plus.set("musicVolume", (int64_t)config_.music_volume);
    plus.set("dimWhenIdle", (int64_t)config_.idle_dim_minutes);
    plus.set("appIcon", config_.app_icon);
    plus.set("homebrewCategory", config_.homebrew_category);
    plus.set("regionsChosen", config_.regions_chosen);
    plus.set("sortChosen", config_.sort_chosen);
    if (by_score) {
        plus.set("sort", config_.sort);
        plus.set("ascending", config_.ascending);
    } else {
        plus.erase("sort");
        plus.erase("ascending");
    }
    {
        const ScoreFilter& sf = config_.score_filter;
        lib::Json f = lib::Json::object();
        f.set("minScore", (int64_t)sf.min_score);
        f.set("genre", std::string(genre_key(sf.genre)));
        f.set("onlyRated", sf.only_rated);
        plus.set("scoreFilter", f);
    }
    plus.set("scoreChips", config_.score_chips);
    plus.set("installedFilter", std::string(config_.installed_filter == InstalledFilter::Installed      ? "installed"
                                            : config_.installed_filter == InstalledFilter::NotInstalled ? "notInstalled"
                                                                                                         : "any"));
    root.set(kOwnKey, plus);
    config_json_ = root;
    const std::string path = lib::join_path(pal::storage().data_root(), "config.json");
    if (!lib::write_file_atomic(path, root.dump(true))) LOG("catalog: could not save %s", path.c_str());
}


std::string console_download_path() { return content::backend().download_root(); }

bool offer_homebrew_catalog(Config& config) {
    if (config.homebrew_catalog_offered) return false;
    config.homebrew_catalog_offered = true;
    std::string& url = config.content_urls[(int)Category::Homebrew];
    if (!url.empty()) return false;
    const std::string own = lib::join_path(lib::join_path(pal::storage().data_root(), "ContentJSONs"),
                                           category_file(Category::Homebrew));
    if (lib::file_exists(own)) {
        LOG("catalog: keeping the Homebrew tab's own list %s (the built-in catalog stays off)", own.c_str());
        return false;
    }
    url = endpoints::kHomebrewCatalog;
    return true;
}

int import_content_urls(const std::string& text, Config& config, std::string& problem) {
    bool ok = false;
    const std::string body = lib::starts_with(text, "\xEF\xBB\xBF") ? text.substr(3) : text;
    lib::Json root = lib::Json::parse(body, &ok);
    if (!ok) {
        std::string inner = lib::trim(body);
        while (!inner.empty() && inner.back() == ',') inner = lib::trim(inner.substr(0, inner.size() - 1));
        root = lib::Json::parse("{" + inner + "}", &ok);
    }
    if (!ok || !root.is_object()) {
        problem = N_("not valid JSON");
        return -1;
    }
    const lib::Json* urls = &root;
    if (root["PREFERENCES"]["CONTENT_URLS"].is_object()) urls = &root["PREFERENCES"]["CONTENT_URLS"];
    else if (root["CONTENT_URLS"].is_object()) urls = &root["CONTENT_URLS"];
    int set = 0;
    for (const auto& [name, value] : urls->members()) {
        for (int i = 0; i < (int)Category::Count; ++i) {
            if (!lib::iequals(name, kConfigSpelling[i]) && !lib::iequals(name, kCategories[i].key)) continue;
            const auto& prefs = root["PREFERENCES"];
            auto sources = read_sources(value, prefs, i);
            if (sources.empty()) break;
            const auto category = (Category)i;
            if (!value.is_array() && !prefs["ADDITIONAL_CONTENT_URLS"].has(kConfigSpelling[i])) {
                const auto& extra = config.additional_sources[i];
                sources.insert(sources.end(), extra.begin(), extra.end());
                ++set;
            } else {
                set += (int)sources.size();
            }
            config.set_sources(category, sources);
            break;
        }
    }
    if (set == 0) problem = N_("no http:// or https:// list addresses");
    return set;
}

std::vector<std::string> connected_usb_drives() {
    std::vector<std::string> drives;
    for (const auto& slot : pal::storage().removable_roots()) {
        std::vector<lib::DirEntry> entries;
        if (lib::usb_ext::handles(slot) || (lib::list_dir(slot, entries, false) && !entries.empty()))
            drives.push_back(lib::ends_with(slot, "/") ? slot : slot + "/");
    }
    return drives;
}

bool resolve_download_destination(Config& config, const std::vector<std::string>& drives) {
    if (!config.download_to_usb) {
        config.download_path = console_download_path();
        return true;
    }
    if (drives.size() == 1) {
        config.download_path = drives.front();
        return true;
    }
    if (!drives.empty() && std::find(drives.begin(), drives.end(), config.download_path) != drives.end()) return true;
    config.download_path.clear();
    return false;
}

}
