#include "store/updater.h"

#include <pthread.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <vector>

#include "core/fs.h"
#include "core/i18n.h"
#include "core/json.h"
#include "core/log.h"
#include "core/sha256.h"
#include "core/text.h"
#include "core/worker.h"
#include "net/url.h"
#include "net/client.h"
#include "net/http.h"
#include "store/github.h"
#include "store/installer.h"
#include "store/sfo.h"
#include "content/api/backend.h"
#include "pal/services.h"

namespace store::updater {

namespace {

std::atomic<State> g_state{State::Idle};
const char* repo() { return content::backend().update_source().repo; }
const char* folder() { return content::backend().update_source().folder; }
const char* file() { return content::backend().update_source().file; }
std::atomic<bool> g_cancel{false};
std::atomic<uint64_t> g_done{0}, g_total{0};
pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
std::string g_version, g_error, g_url, g_sha, g_changelog;
uint64_t g_size = 0;
pthread_t g_thread;
bool g_joinable = false;
std::atomic<uint64_t> g_start_at{0};
std::atomic<bool> g_waiting{false};
bool g_queue_tried = false, g_queued = false;

void fail(const std::string& why) {
    pthread_mutex_lock(&g_lock);
    g_error = why;
    pthread_mutex_unlock(&g_lock);
    LOG("update: %s", why.c_str());
    g_state = State::Failed;
}

void* check_main(void*) {
    pal::threads().set_background_priority();
    while (pal::clock().now_ms() < g_start_at && !g_cancel) usleep(100 * 1000);
    g_waiting = false;
    if (g_cancel) return nullptr;
    g_state = State::Checking;
    const github::Answer answer = github::latest_release(repo());
    if (answer.outcome == github::Outcome::NoRelease || answer.outcome == github::Outcome::Limited ||
        answer.outcome == github::Outcome::Failed) {
        fail(answer.response.status < 0 ? N_("Could not reach GitHub.") : N_("GitHub did not answer the update check."));
        return nullptr;
    }
    std::string tag, url, sha;
    uint64_t size = 0;
    if (!parse_release(answer.response.body, tag, url, size, sha)) {
        fail(N_("The release could not be read."));
        return nullptr;
    }
    LOG("update: latest release %s, this build %s%s", tag.c_str(), current_version().c_str(),
        url.empty() ? ", no .pkg attached" : "");
    if (!newer(tag, current_version())) {
        g_state = State::Current;
        return nullptr;
    }
    if (url.empty()) {
        fail(N_("The new release has no package to download."));
        return nullptr;
    }
    pthread_mutex_lock(&g_lock);
    g_version = github::version_of_tag(tag);
    g_url = url;
    g_size = size;
    g_sha = sha;
    g_changelog = release_changes(answer.release.json["body"].str());
    pthread_mutex_unlock(&g_lock);
    g_state = State::Available;
    return nullptr;
}

void* download_main(void*) {
    pal::threads().set_background_priority();
    pthread_mutex_lock(&g_lock);
    const std::string url = g_url, sha = g_sha;
    const uint64_t size = g_size;
    pthread_mutex_unlock(&g_lock);
    lib::make_dirs(folder());
    const std::string temp = std::string(file()) + ".new";
    lib::HttpRequest r = lib::make_request(lib::Fetch::Package, url);
    if (url.find("/releases/assets/") != std::string::npos) r.headers.emplace_back("Accept", "application/octet-stream");
    auto progress = [](uint64_t done, uint64_t total) {
        g_done = done;
        if (total) g_total = total;
        return !g_cancel.load();
    };
    lib::HttpResponse resp = lib::http_download(r, temp, progress, true);
    if (!resp.ok() && resp.status < 0 && !g_cancel && !sha.empty()) {
        LOG("update: %s; trying again without the certificate check (the file is checked by its SHA-256)",
            resp.error.c_str());
        r.verify_certificate = false;
        resp = lib::http_download(r, temp, progress, true);
    }
    if (g_cancel) {
        lib::remove_file(temp + ".part");
        g_state = State::Available;
        return nullptr;
    }
    if (!resp.ok()) {
        LOG("update: download failed: status %d %s", resp.status, resp.error.c_str());
        fail(lib::describe_failure(resp));
        return nullptr;
    }
    const uint64_t on_disk = lib::file_size(temp);
    if (size && on_disk != size) {
        LOG("update: the file is %llu bytes, the release says %llu", (unsigned long long)on_disk, (unsigned long long)size);
        lib::remove_file(temp);
        fail(N_("The download is the wrong size."));
        return nullptr;
    }
    if (!sha.empty() && !lib::iequals(lib::sha256_file(temp), sha)) {
        lib::remove_file(temp);
        fail(N_("The download did not match its checksum."));
        return nullptr;
    }
    lib::remove_file(file());
    if (!lib::rename_file(temp, file())) {
        fail(N_("Could not save the package."));
        return nullptr;
    }
    LOG("update: package saved to %s", file());
    g_state = State::Downloaded;
    return nullptr;
}

void start(void* (*fn)(void*)) {
    if (g_joinable) {
        pthread_join(g_thread, nullptr);
        g_joinable = false;
    }
    pthread_mutex_lock(&g_lock);
    g_error.clear();
    pthread_mutex_unlock(&g_lock);
    g_joinable = lib::start_thread([fn] { fn(nullptr); }, &g_thread);
    if (!g_joinable) fail(N_("Could not start."));
}

}

std::string current_version() {
#ifdef LIB_VERSION
    return LIB_VERSION;
#else
    return "0";
#endif
}

bool newer(const std::string& release, const std::string& running) {
    return compare_app_versions(release, running) == 1;
}

bool parse_release(const std::string& json, std::string& tag, std::string& url, uint64_t& size, std::string& sha256) {
    github::Release release;
    const bool ok = github::parse_release(json, release);
    tag = release.tag;
    url.clear();
    sha256.clear();
    size = 0;
    for (const github::Asset& a : release.assets) {
        if (!lib::ends_with(lib::lower(a.name), ".pkg")) continue;
        url = a.api_url.find("/releases/assets/") != std::string::npos ? a.api_url : a.download_url;
        size = a.size;
        sha256 = a.sha256;
        break;
    }
    return ok;
}

namespace {

// Markdown to plain text: drops bold and code marks and keeps a link's words.
std::string plain(std::string line) {
    line = lib::replace_all(lib::replace_all(line, "**", ""), "`", "");
    for (size_t open = line.find('['); open != std::string::npos; open = line.find('[', open)) {
        const size_t mid = line.find("](", open), close = mid == std::string::npos ? mid : line.find(')', mid);
        if (close == std::string::npos) break;
        line = line.substr(0, open) + line.substr(open + 1, mid - open - 1) + line.substr(close + 1);
    }
    return line;
}

std::string heading_of(const std::string& line) {
    const size_t text = line.find_first_not_of('#');
    return text == std::string::npos ? std::string() : lib::lower(lib::trim(line.substr(text)));
}

}

std::string release_changes(const std::string& notes) {
    const std::vector<std::string> lines = lib::split(lib::replace_all(notes, "\r", ""), '\n');
    bool has_changes = false;
    for (const std::string& raw : lines) {
        const std::string line = lib::trim(raw);
        if (lib::starts_with(line, "#") && heading_of(line) == "changes") has_changes = true;
    }
    std::string out;
    bool taking = !has_changes;
    int kept = 0;
    for (const std::string& raw : lines) {
        const std::string line = lib::trim(raw);
        if (lib::starts_with(line, "#")) {
            const std::string heading = heading_of(line);
            if (has_changes) taking = heading == "changes";
            else if (heading == "install" || heading == "source code") break;
            continue;
        }
        if (!taking || line.empty() || kept >= 80) continue;
        const bool item = lib::starts_with(line, "* ") || lib::starts_with(line, "- ");
        out += (out.empty() ? "" : "\n") + std::string(item ? "- " : "") + plain(item ? lib::trim(line.substr(2)) : line);
        ++kept;
    }
    return out;
}

void check(int delay_ms) {
    if (g_waiting) {
        g_start_at = 0;
        return;
    }
    const State s = g_state;
    if (s == State::Checking || s == State::Downloading) return;
    g_cancel = false;
    g_start_at = pal::clock().now_ms() + (uint64_t)std::max(0, delay_ms);
    g_waiting = delay_ms > 0;
    g_state = delay_ms > 0 ? State::Idle : State::Checking;
    start(check_main);
}

void download() {
    if (g_state != State::Available) return;
    g_cancel = false;
    g_done = 0;
    g_total = 0;
    g_state = State::Downloading;
    g_queue_tried = false;
    g_queued = false;
    start(download_main);
}

void cancel() { g_cancel = true; }

Item self_item() {
    Item item;
    item.name = "PKG Manager";
    item.title_id = content::backend().self_title_id();
    return item;
}

std::string queue_for_xmb() {
    if (g_state != State::Downloaded || g_queue_tried) return "";
    g_queue_tried = true;
    content::Backend& backend = content::backend();
    if (!backend.caps().pending_tasks) return "";
    const Item item = self_item();
    std::string removed;
    if (backend.remove_waiting(item, removed)) LOG("update: removed an older update waiting in the XMB");
    const InstallResult result = backend.install_local(file(), item);
    if (!result.ok) {
        LOG("update: could not queue %s in the XMB, it stays there: %s", file(), result.message.c_str());
        return "";
    }
    LOG("update: queued in the XMB");
    g_queued = true;
    return result.message;
}

bool queued() { return g_queued; }

State state() { return g_state; }

std::string available_version() {
    pthread_mutex_lock(&g_lock);
    std::string v = g_version;
    pthread_mutex_unlock(&g_lock);
    return v;
}

std::string changelog() {
    pthread_mutex_lock(&g_lock);
    std::string v = g_changelog;
    pthread_mutex_unlock(&g_lock);
    return v;
}

std::string error() {
    pthread_mutex_lock(&g_lock);
    std::string v = g_error;
    pthread_mutex_unlock(&g_lock);
    return v;
}

void progress(uint64_t& done, uint64_t& total) {
    done = g_done;
    total = g_total ? g_total.load() : g_size;
}

void shutdown() {
    g_cancel = true;
    if (g_joinable && (g_state == State::Checking || g_state == State::Downloading)) pthread_detach(g_thread);
    else if (g_joinable) pthread_join(g_thread, nullptr);
    g_joinable = false;
}

namespace {

std::string xml_attribute(const std::string& tag, const char* name) {
    const std::string key = std::string(" ") + name + "=";
    size_t at = tag.find(key);
    if (at == std::string::npos) return "";
    at += key.size();
    if (at >= tag.size() || (tag[at] != '"' && tag[at] != '\'')) return "";
    const char quote = tag[at];
    const size_t end = tag.find(quote, at + 1);
    if (end == std::string::npos) return "";
    return tag.substr(at + 1, end - at - 1);
}

bool plain_title_id(const std::string& id) {
    return id.size() == 9 && id.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789") == std::string::npos;
}

}

std::string title_patch_list_url(const std::string& title_id) {
    return "https://a0.ww.np.dl.playstation.net/tpl/np/" + title_id + "/" + title_id + "-ver.xml";
}

bool parse_title_patches(const std::string& xml, const std::string& title_id, std::vector<TitlePatch>& out) {
    out.clear();
    const std::string trimmed = lib::trim(xml);
    if (trimmed.empty()) return true;
    const size_t head = trimmed.find("<titlepatch");
    if (head == std::string::npos) return false;
    const size_t head_end = trimmed.find('>', head);
    if (head_end == std::string::npos) return false;
    const std::string said = xml_attribute(trimmed.substr(head, head_end - head), "titleid");
    if (!said.empty() && said != title_id) return false;
    for (size_t at = trimmed.find("<package", head_end); at != std::string::npos; at = trimmed.find("<package", at + 1)) {
        const size_t end = trimmed.find('>', at);
        if (end == std::string::npos) return false;
        const std::string tag = trimmed.substr(at, end - at);
        TitlePatch p;
        p.version = xml_attribute(tag, "version");
        p.url = xml_attribute(tag, "url");
        p.sha1 = xml_attribute(tag, "sha1sum");
        p.system_version = xml_attribute(tag, "ps3_system_ver");
        p.size = strtoull(xml_attribute(tag, "size").c_str(), nullptr, 10);
        if (p.version.empty() || !lib::is_web_url(p.url)) continue;
        out.push_back(std::move(p));
    }
    std::stable_sort(out.begin(), out.end(),
                     [](const TitlePatch& a, const TitlePatch& b) { return compare_app_versions(a.version, b.version) < 0; });
    return true;
}

TitlePatchCheck check_title_patches(const std::string& title_id) {
    TitlePatchCheck check;
    if (!plain_title_id(title_id)) {
        check.problem = N_("This app has an invalid title ID.");
        return check;
    }
    lib::HttpRequest r = lib::make_request(lib::Fetch::Api, title_patch_list_url(title_id));
    r.verify_certificate = false;
    const lib::HttpResponse resp = lib::http_request(r);
    if (resp.status == 404 || (resp.ok() && lib::trim(resp.body).empty())) {
        LOG("title update: %s: Sony lists no update", title_id.c_str());
        check.ok = true;
        return check;
    }
    if (!resp.ok()) {
        LOG("title update: %s: status %d %s", title_id.c_str(), resp.status, resp.error.c_str());
        check.problem = lib::describe_failure(resp);
        return check;
    }
    if (!parse_title_patches(resp.body, title_id, check.patches)) {
        LOG("title update: %s: the answer is not a patch list (%zu bytes)", title_id.c_str(), resp.body.size());
        check.problem = N_("PlayStation Store: an answer PKG Manager could not read. Try again later.");
        return check;
    }
    check.ok = true;
    LOG("title update: %s: %zu updates listed, newest %s", title_id.c_str(), check.patches.size(),
        check.patches.empty() ? "none" : check.patches.back().version.c_str());
    return check;
}

std::vector<TitlePatch> newer_patches(const std::vector<TitlePatch>& patches, const std::string& installed) {
    std::vector<TitlePatch> out;
    for (const TitlePatch& p : patches)
        if (installed.empty() || compare_app_versions(p.version, installed) > 0) out.push_back(p);
    return out;
}

Item title_patch_item(const Item& title, const TitlePatch& patch) {
    Item item;
    item.url = patch.url;
    item.title_id = title.title_id;
    item.region = title.region;
    item.name = title.name + " v" + patch.version;
    item.version = patch.version;
    item.size = patch.size;
    item.size_exact = patch.size > 0;
    item.category = Category::Updates;
    const std::string file = lib::file_name(patch.url);
    if (file.size() >= 36 && file[6] == '-' && file[16] == '_' && file[19] == '-') item.content_id = file.substr(0, 36);
    return item;
}

}
