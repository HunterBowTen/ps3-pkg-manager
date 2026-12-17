#include "content/ps3/rules_ps3.h"

#include <ctype.h>
#include <dirent.h>
#include <string.h>

#include <set>

#include "core/fs.h"
#include "core/i18n.h"
#include "core/log.h"
#include "core/text.h"
#include "net/url.h"
#include "pal/services.h"
#include "content/ps3/ps3_license.h"

namespace content::ps3 {

using store::Category;
using store::Item;

namespace {

const std::vector<Category> kTabOrder = {Category::Homebrew, Category::Games,   Category::PS2,     Category::PS1,
                                         Category::PSP,      Category::DLC,     Category::Themes,  Category::Avatars,
                                         Category::Demos,    Category::Updates, Category::Apps,    Category::Tools,
                                         Category::Emulators};

bool is_demo_name(const std::string& name) {
    const std::string n = lib::lower(name);
    if (n.find("trial to full") != std::string::npos) return false;
    if (n.find("\xE4\xBD\x93\xE9\xA8\x93\xE7\x89\x88") != std::string::npos) return true;
    if (n.find("\xEC\xB2\xB4\xED\x97\x98\xED\x8C\x90") != std::string::npos) return true;
    auto word = [&](const char* w) {
        const size_t len = strlen(w);
        for (size_t at = n.find(w); at != std::string::npos; at = n.find(w, at + 1)) {
            const bool start = at == 0 || !isalnum((unsigned char)n[at - 1]);
            const bool end = at + len >= n.size() || !isalpha((unsigned char)n[at + len]);
            if (start && end) return true;
        }
        return false;
    };
    return word("demo") || word("trial");
}

Category classic_platform(const Item& item) {
    const std::string& n = item.name;
    if (is_demo_name(n)) return Category::Demos;
    if (lib::icontains(n, "(PSX)") || lib::icontains(n, "(PS1") || lib::icontains(n, "(PSone")) return Category::PS1;
    if (lib::icontains(n, "(PS2")) return Category::PS2;
    if (lib::icontains(n, "(Minis)") || lib::icontains(n, "(PSP)") || lib::icontains(n, "PS3/PSP)")) return Category::PSP;
    if (item.title_id.size() == 9 && item.title_id[0] == 'U' && (item.title_id[1] == 'L' || item.title_id[1] == 'C'))
        return Category::PSP;
    if (item.title_id.size() == 9 && lib::starts_with(item.title_id, "NP")) {
        const char kind = item.title_id[3], region = item.title_id[2];
        if (kind == 'J' || kind == 'I' || kind == 'E' || (kind == 'F' && region == 'E')) return Category::PS1;
        if (kind == 'D' || kind == 'C') return Category::PS2;
        if (kind == 'Z' || kind == 'G' || kind == 'H') return Category::PSP;
    }
    return Category::Games;
}

bool title_id_shaped(const std::string& name) {
    return name.size() == 9 && name.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789") == std::string::npos;
}

}

const std::vector<Category>& tab_order() { return kTabOrder; }

Category classify_game(const Item& item) { return store::is_app(item) ? Category::Apps : classic_platform(item); }

Box box(const Item& item) {
    if (lib::icontains(item.name, "(PSX)") || lib::icontains(item.name, "(PS1")) return Box::PS1;
    if (lib::icontains(item.name, "(PS2")) return Box::PS2;
    if (lib::icontains(item.name, "(PSP)")) return Box::PSP;
    return Box::PS3;
}

bool parse_package_header(const std::string& b, store::PackageHeader& out) {
    if (b.size() < 0x60 || memcmp(b.data(), "\x7F" "PKG", 4) != 0) return false;
    out.content_id.assign(b.data() + 0x30, strnlen(b.data() + 0x30, 36));
    out.content_type = 0;
    out.package_type = "PS3";
    return out.content_id.size() >= 16;
}

const char* license_label(const std::string& value) {
    store::license::Key key{};
    return store::license::rap_missing(value) ? N_("Missing from list - package only") :
           lib::iequals(value, "NOT REQUIRED") ? N_("Not required by list") :
           value.empty() ? N_("Not supplied by list") :
           store::license::decode_rap(value, key) ? N_("Supplied by list") : N_("Invalid in list");
}

Installed scan_installed(const std::string& system_root) {
    Installed out;
    const std::string games = lib::join_path(system_root, "game");
    if (DIR* dir = opendir(games.c_str())) {
        while (dirent* e = readdir(dir)) {
            const std::string name = e->d_name;
            if (title_id_shaped(name)) out.apps.insert(name);
        }
        closedir(dir);
    }
    out.patches = out.apps;
    return out;
}

std::string installed_sfo(const std::string& system_root, const Item& item) {
    std::string bytes;
    lib::read_file(lib::join_path(system_root, "game/" + item.title_id + "/PARAM.SFO"), bytes, 1 << 20);
    return bytes;
}

std::string delete_problem(const std::string& system_root, const Item& item, const char* self_title_id) {
    if (item.title_id == self_title_id) return N_("This title cannot be removed from PKG Manager.");
    if (item.category == Category::DLC || item.category == Category::Themes || item.category == Category::Avatars)
        return N_("Select the installed game itself to remove it.");
    if (!lib::dir_exists(lib::join_path(system_root, "game/" + item.title_id))) return N_("This title is not installed.");
    return "";
}

void import_pkgi_lists(store::Config& config, const std::function<void()>& save_config, const std::string& pkgi) {
    const std::string marker = lib::join_path(pal::storage().data_root(), "pkgi-imported");
    std::string seen_text;
    lib::read_file(marker, seen_text, 64 * 1024);
    std::set<std::string> seen;
    for (const std::string& line : lib::split(seen_text, '\n'))
        if (!lib::trim(line).empty()) seen.insert(lib::trim(line));
    std::string pkgi_config;
    lib::read_file(lib::join_path(pkgi, "config.txt"), pkgi_config, 64 * 1024);
    const std::vector<std::string> config_lines = lib::split(pkgi_config, '\n');
    const std::string dest = lib::join_path(pal::storage().data_root(), "ContentJSONs");
    std::vector<std::string> taken;
    bool urls_changed = false;
    int copied = 0;
    for (int i = 0; i < (int)Category::Count; ++i) {
        const char* name = store::category_pkgi_file((Category)i);
        if (!name) continue;
        const std::string file_mark = std::string("file ") + name;
        const std::string target = lib::join_path(dest, name);
        std::string body;
        if (!seen.count(file_mark) && !lib::file_exists(target) &&
            lib::read_file(lib::join_path(pkgi, name), body, store::kMaxListBytes)) {
            lib::make_dirs(dest);
            if (lib::write_file_atomic(target, body)) {
                ++copied;
                taken.push_back(file_mark);
            }
        }
        const std::string file(name);
        const std::string key = file == "pkgi.txt" ? std::string("url") : "url_" + file.substr(5, file.size() - 9);
        for (const std::string& raw : config_lines) {
            const std::string line = lib::trim(raw);
            if (!lib::starts_with(line, key + " ") && !lib::starts_with(line, key + "\t")) continue;
            const std::string url = lib::trim(line.substr(key.size()));
            const std::string url_mark = "url " + key + " " + url;
            if (!lib::is_web_url(url) || seen.count(url_mark)) continue;
            seen.insert(url_mark);
            taken.push_back(url_mark);
            if (config.content_urls[i].empty()) {
                config.content_urls[i] = url;
                urls_changed = true;
            }
        }
    }
    if (urls_changed) save_config();
    if (taken.empty()) return;
    for (const std::string& line : taken) seen_text += line + "\n";
    lib::write_file_atomic(marker, seen_text);
    LOG("catalog: PKGi import: %d databases copied%s", copied, urls_changed ? ", list addresses added" : "");
}

}
