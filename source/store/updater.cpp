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

}
