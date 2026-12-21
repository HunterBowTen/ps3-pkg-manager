#include "store/installer.h"
#include "core/i18n.h"
#include "store/sfo.h"
#include "store/downloads.h"

#include <ctype.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>

#include <algorithm>
#include <map>
#include <mutex>
#include <set>

#include "core/fs.h"
#include "core/log.h"
#include "core/text.h"
#include "core/worker.h"
#include "net/http.h"
#include "pal/services.h"
#include "content/api/backend.h"
#include "core/redraw.h"
#include "net/client.h"
#include "net/url.h"

namespace store {

using lib::T;
using lib::Tf;

namespace {

std::set<std::string> g_apps, g_patches, g_addcont;
bool g_scanned = false;
uint32_t g_installed_generation = 0;
uint32_t g_scans = 0;
uint64_t g_scanned_at = 0;

}

namespace {
using InstalledSets = content::Installed;

InstalledSets read_installed() { return content::backend().scan_installed(); }

void apply_installed(InstalledSets& found) {
    const bool changed = found.apps != g_apps || found.patches != g_patches || found.addcont != g_addcont;
    g_apps = std::move(found.apps);
    g_patches = std::move(found.patches);
    g_addcont = std::move(found.addcont);
    if (!g_scanned) LOG("installed: %zu apps, %zu updates, %zu add-on folders", g_apps.size(), g_patches.size(),
                        g_addcont.size());
    g_scanned = true;
    ++g_scans;
    if (changed) {
        ++g_installed_generation;
        lib::request_redraw();
    }
}

bool g_reading_installed = false;
}

void refresh_installed(bool force) {
    const uint64_t now = pal::clock().now_ms();
    const uint64_t rescan_ms = content::backend().rescan_interval_ms();
    if (g_scanned && !force && now - g_scanned_at < rescan_ms) return;
    g_scanned_at = now;
    if (!g_scanned || force) {
        InstalledSets found = read_installed();
        apply_installed(found);
        return;
    }
    if (g_reading_installed) return;
    g_reading_installed = true;
    lib::async<InstalledSets>(
        nullptr, [] { return read_installed(); },
        [](InstalledSets& found) {
            g_reading_installed = false;
            apply_installed(found);
        },
        0);
}

bool is_installed(const Item& item) {
    if (!g_scanned) refresh_installed();
    switch (item.category) {
        case Category::Updates: return g_patches.count(item.title_id) > 0;
        case Category::DLC: return g_addcont.count(item.title_id) > 0;
        case Category::Themes:
        case Category::Avatars: return false;
        default:
            if (!g_apps.count(item.title_id)) return false;
            if (!item.details().shared_title_id) return true;
            return !item.details().package_version.empty() &&
                   compare_app_versions(item.details().package_version, installed_package_version(item)) == 0;
    }
}

uint32_t installed_generation() { return g_installed_generation; }
bool install_detectable(Category category) {
    return category != Category::Themes && category != Category::Avatars && category != Category::DLC;
}


std::string app_delete_problem(const Item& item) {
    if (item.title_id.size() != 9 || item.title_id.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789") != std::string::npos)
        return N_("This app has an invalid title ID.");
    return content::backend().delete_problem(item);
}

bool is_installed_version(const Item& item) {
    if (!is_installed(item)) return false;
    static uint32_t generation = 0;
    static std::map<std::string, std::string> known;
    if (generation != g_installed_generation || known.size() > 1024) {
        known.clear();
        generation = g_installed_generation;
    }
    auto found = known.find(item.title_id);
    if (found == known.end()) found = known.emplace(item.title_id, content::backend().installed_content_id(item)).first;
    return found->second.empty() || item.content_id.size() != 36 || found->second == item.content_id;
}

std::string installed_app_sfo(const Item& item) {
    if (item.title_id.size() != 9 || item.title_id.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789") != std::string::npos)
        return "";
    return content::backend().installed_sfo(item);
}

namespace {
lib::Json g_pending = lib::Json::array();
std::string g_pending_path;
uint64_t g_polled_at = 0;
std::map<std::string, InstallTaskProgress> g_install_progress;
struct Wait {
    uint64_t ms = 0, seen = 0, checked = 0;
    bool started = false;
};
std::map<std::string, Wait> g_waits;
constexpr uint64_t kSlowCheckMs = 15000;

void update_install_progress(const std::string& path, const InstallTaskProgress& progress) {
    const auto previous = g_install_progress.find(path);
    if (previous == g_install_progress.end() || previous->second.state != progress.state ||
        previous->second.percent != progress.percent || previous->second.done != progress.done ||
        previous->second.total != progress.total || previous->second.message != progress.message ||
        previous->second.attention != progress.attention) {
        g_install_progress[path] = progress;
        lib::request_redraw();
    }
}

std::string wait_text() {
    const uint64_t seconds = kInstallVerifyTimeoutMs / 1000;
    return seconds >= 120 ? Tf("{1} min", {std::to_string(seconds / 60)}) : Tf("{1} s", {std::to_string(seconds)});
}

std::string stall_message(const lib::Json& record, bool copied) {
    const std::string name = record["name"].str(), version = record["version"].str(), wait = wait_text();
    std::string text;
    if (copied)
        text = version.empty()
            ? Tf("{1}: copying finished, but the console has not registered this package after {2}.", {name, wait})
            : Tf("{1}: copying finished, but the console has not registered version {2} after {3}.", {name, version, wait});
    else
        text = version.empty()
            ? Tf("{1}: the console has not reported on this install for {2}, so it cannot be confirmed.", {name, wait})
            : Tf("{1}: the console has not reported on this install for {2}, so it cannot be confirmed as version {3}.",
                 {name, wait, version});
    return text + " " + T("It is not marked as installed and the PKG is kept. Check Notifications > Downloads on the console, "
                          "then choose Check again, or Stop waiting to release the task and retry Install.");
}

std::string release_stall_message(const lib::Json& record, const std::string& problem) {
    const std::string name = record["name"].str();
    return (record["version"].str().empty()
                ? Tf("{1}: the install copy finished, but the console has not released its install task.", {name})
                : Tf("{1} is installed and verified, but the console has not released its install task.", {name})) +
           " " + (problem.empty() ? "" : problem + " ") +
           T("The PKG is kept. Remove the finished entry from Notifications > Downloads, then choose Check again.");
}

InstallTaskProgress recorded_progress(const lib::Json& record) {
    InstallTaskProgress progress{InstallTaskState::Pending, N_("Preparing installation...")};
    if (record["stalled"].boolean()) {
        progress.message = stall_message(record, true);
        progress.percent = 99;
        progress.attention = InstallAttention::VerificationStalled;
    } else if (record["release_stalled"].boolean()) {
        progress.message = release_stall_message(record, "");
        progress.percent = 99;
        progress.attention = InstallAttention::ReleaseStalled;
    } else if (record["failed"].boolean() || record["start_failed"].boolean()) {
        progress.state = InstallTaskState::Failed;
        progress.message = Tf("Download complete; installation failed. {1} Downloaded PKG kept. The console still holds the failed task.",
                              {record["failure"].str(T("The install did not start."))});
        progress.attention = InstallAttention::FailedTaskHeld;
    }
    return progress;
}

void load_pending() {
    const std::string path = lib::join_path(pal::storage().data_root(), "pending-installs.json");
    if (path == g_pending_path) return;
    g_pending_path = path;
    g_install_progress.clear();
    g_waits.clear();
    std::string bytes; bool ok = false;
    g_pending = lib::read_file(path, bytes, 1 << 20) ? lib::Json::parse(bytes, &ok) : lib::Json();
    if (!ok || !g_pending.is_array()) g_pending = lib::Json::array();
    for (const auto& pending : g_pending.items())
        g_install_progress[pending["path"].str()] = recorded_progress(pending);
}
void save_pending() { lib::write_file_atomic(g_pending_path, g_pending.dump()); }

uint64_t waited(lib::Json& record) {
    Wait& wait = g_waits[record["path"].str()];
    const uint64_t now = pal::clock().now_ms();
    if (!wait.started) {
        wait.started = true;
        const int64_t before = record["waited_ms"].integer();
        wait.ms = before > 0 ? (uint64_t)before : 0;
    } else {
        wait.ms += std::min<uint64_t>(now - wait.seen, 5000);
    }
    wait.seen = now;
    const uint64_t step = std::max<uint64_t>(1, std::min<uint64_t>(10000, kInstallVerifyTimeoutMs / 4));
    record.set("waited_ms", (int64_t)(wait.ms / step * step));
    return wait.ms;
}

void end_wait(lib::Json& record) {
    g_waits.erase(record["path"].str());
    record.erase("waited_ms");
}

bool too_soon(const std::string& path, bool force) {
    Wait& wait = g_waits[path];
    const uint64_t now = pal::clock().now_ms();
    if (!force && wait.checked && now - wait.checked < kSlowCheckMs) return true;
    wait.checked = now ? now : 1;
    return false;
}


std::string installed_version(const std::string& title_id) {
    Item item;
    item.title_id = title_id;
    const std::string sfo = installed_app_sfo(item);
    return sfo_string(sfo, "TITLE_ID") == title_id ? sfo_string(sfo, "APP_VER") : std::string();
}
}

std::string installed_package_version(const Item& item) {
    static uint32_t cached_generation = 0;
    static std::map<std::string, std::string> versions;
    if (cached_generation != g_scans || versions.size() > 4096) {
        versions.clear();
        cached_generation = g_scans;
    }
    auto found = versions.find(item.title_id);
    if (found == versions.end()) found = versions.emplace(item.title_id, installed_version(item.title_id)).first;
    return found->second;
}

bool update_available(const Item& item) {
    const std::string& offered = item.details().package_version;
    if (offered.empty() || (item.category != Category::Homebrew && item.category != Category::Emulators) ||
        item.details().shared_title_id || !is_installed(item))
        return false;
    return compare_app_versions(offered, installed_package_version(item)) == 1;
}

bool installation_uses_file(const std::string& path) {
    load_pending();
    for (const auto& pending : g_pending.items()) if (pending["path"].str() == path) return true;
    return false;
}

bool installations_pending() {
    load_pending();
    return !g_pending.items().empty();
}

InstallTaskProgress installation_progress(const std::string& path) {
    load_pending();
    const auto found = g_install_progress.find(path);
    return found == g_install_progress.end() ? InstallTaskProgress{} : found->second;
}

bool delete_downloaded_package(const std::string& path, std::string& problem) {
    return downloads().delete_files(path, problem);
}

namespace {
std::string usb_copies_path() { return lib::join_path(pal::storage().data_root(), "usb-copies.json"); }

lib::Json read_usb_copies() {
    std::string bytes;
    bool ok = false;
    lib::Json list = lib::read_file(usb_copies_path(), bytes, 1 << 20) ? lib::Json::parse(bytes, &ok) : lib::Json();
    return ok && list.is_array() ? list : lib::Json::array();
}
}

void remember_usb_copy(const std::string& path, const Item& item) {
    lib::Json list = read_usb_copies();
    for (const auto& copy : list.items())
        if (copy["path"].str() == path) return;
    lib::Json copy = lib::Json::object();
    copy.set("path", path);
    copy.set("name", item.name);
    copy.set("title", item.title_id);
    copy.set("category", (int)item.category);
    list.push(copy);
    lib::write_file_atomic(usb_copies_path(), list.dump());
    LOG("usb: %s is remembered until %s is installed", path.c_str(), item.title_id.c_str());
}

std::vector<UsbCopy> take_installed_usb_copies() {
    std::vector<UsbCopy> out;
    const lib::Json list = read_usb_copies();
    if (list.items().empty()) return out;
    lib::Json kept = lib::Json::array();
    for (const auto& copy : list.items()) {
        Item item;
        item.title_id = copy["title"].str();
        item.category = (Category)copy["category"].integer();
        if (!is_installed(item)) kept.push(copy);
        else out.push_back({copy["path"].str(), copy["name"].str()});
    }
    if (!out.empty()) lib::write_file_atomic(usb_copies_path(), kept.dump());
    return out;
}

InstallResult install_local(const std::string& file, const Item& item) {
    if (const std::string problem = install_problem(file, item); !problem.empty()) return {false, problem};
    const std::string baseline = installed_version(item.title_id);
    auto result = content::backend().install_local(file, item);
    downloads().set_install_status(file, result.ok || result.by_hand ?
        (result.task_id >= 0 ? DownloadInstallState::Installing : DownloadInstallState::None) : DownloadInstallState::Failed,
        result.message);
    if (result.task_id < 0) {
        if (result.by_hand) update_install_progress(file, {});
        else if (!result.ok) update_install_progress(file, {InstallTaskState::Failed, result.message});
        return result;
    }
    std::string sfo;
    content::backend().read_package_sfo(file, sfo);
    auto record = lib::Json::object();
    record.set("path", file); record.set("id", item.title_id); record.set("name", item.name);
    record.set("task", result.task_id); record.set("category", (int)item.category);
    record.set("start_failed", !result.ok);
    record.set("size", (int64_t)lib::file_size(file));
    record.set("version", sfo_string(sfo, "TITLE_ID") == item.title_id ? sfo_string(sfo, "APP_VER") : "");
    record.set("baseline", baseline);
    load_pending(); g_pending.push(record); save_pending();
    g_waits.erase(file);
    update_install_progress(file, {InstallTaskState::Pending, N_("Preparing installation...")});
    return result;
}

std::vector<std::string> installer_tick(bool force) {
    std::vector<std::string> messages;
    load_pending();
    const uint64_t now = pal::clock().now_ms();
    if (!force && now - g_polled_at < 1500) return messages;
    g_polled_at = now;
    lib::Json remaining = lib::Json::array();
    std::vector<std::pair<std::string, std::string>> to_delete;
    for (const auto& pending : g_pending.items()) {
        const std::string name = pending["name"].str(), path = pending["path"].str();
        const int32_t task = (int32_t)pending["task"].integer(-1);
        const bool previously_failed = pending["failed"].boolean() || pending["start_failed"].boolean();
        const bool stalled = pending["stalled"].boolean(), release_stalled = pending["release_stalled"].boolean();
        if ((stalled || release_stalled || pending["failure_reported"].boolean()) && too_soon(path, force)) {
            remaining.push(pending); continue;
        }
        const auto progress = previously_failed ? InstallTaskProgress{InstallTaskState::Failed, pending["failure"].str(T("The install did not start."))} :
            content::backend().query_task(task);

        if (progress.state == InstallTaskState::Pending) {
            auto record = pending;
            end_wait(record);
            if (stalled) {
                record.erase("stalled");
                downloads().set_install_status(path, DownloadInstallState::Installing, "Installing");
            }
            update_install_progress(path, progress);
            remaining.push(record); continue;
        }
        if (progress.state == InstallTaskState::Failed) {
            std::string problem;
            const bool released = content::backend().release_task(task, true, problem);
            const std::string message = released
                ? Tf("Download complete; installation failed. {1} Downloaded PKG kept. Failed task cleared; retry Install.",
                     {progress.message})
                : Tf("Download complete; installation failed. {1} Downloaded PKG kept.", {progress.message}) + " " + problem;
            downloads().set_install_status(path, DownloadInstallState::Failed, message);
            if (!pending["failure_reported"].boolean() || released)
                messages.push_back(name + ": " + message);
            InstallTaskProgress shown{InstallTaskState::Failed, message};
            if (!released) {
                auto record = pending;
                end_wait(record);
                record.erase("stalled");
                record.set("failed", true); record.set("failure", progress.message); record.set("failure_reported", true);
                remaining.push(record);
                shown.attention = InstallAttention::FailedTaskHeld;
            } else {
                g_waits.erase(path);
            }
            update_install_progress(path, shown);
            if (!pending["failure_reported"].boolean()) LOG("installer: task %lld failed: %s; kept %s", (long long)pending["task"].integer(), progress.message.c_str(), path.c_str());
            continue;
        }

        const bool copied = progress.state == InstallTaskState::Complete;
        const bool written = false;
        Item item; item.title_id = pending["id"].str();
        item.category = (Category)pending["category"].integer();
        refresh_installed(true);
        const std::string installed = installed_app_sfo(item), expected = pending["version"].str();
        const bool version_matches = !expected.empty() && sfo_string(installed, "TITLE_ID") == item.title_id &&
            compare_app_versions(sfo_string(installed, "APP_VER"), expected) == 0;
        const bool newly_installed = pending.has("baseline") &&
            compare_app_versions(pending["baseline"].str(), expected) != 0;
        const bool verified = version_matches && (copied || newly_installed);
        const bool unverifiable = copied && expected.empty();
        if (!verified && !unverifiable) {
            auto record = pending;
            record.erase("verified");
            const uint64_t ms = waited(record);
            InstallTaskProgress shown = progress;
            if (copied) {
                shown.state = InstallTaskState::Pending;
                shown.percent = 99;
                shown.message = N_("Finalizing installation...");
            }
            if (stalled || ms >= kInstallVerifyTimeoutMs) {
                const std::string message = stall_message(record, copied);
                if (!stalled) {
                    record.set("stalled", true);
                    downloads().set_install_status(path, DownloadInstallState::Unverified, message);
                    messages.push_back(message);
                    LOG("installer: task %d: version %s not registered after %llu ms (%s); kept %s", task, expected.c_str(),
                        (unsigned long long)ms, copied ? "copy complete" : "no progress report", path.c_str());
                }
                shown.message = message;
                shown.attention = InstallAttention::VerificationStalled;
            }
            update_install_progress(path, shown);
            remaining.push(record); continue;
        }

        std::string release_problem;
        if (!content::backend().release_task(task, false, release_problem)) {
            auto record = pending;
            if (!record["release_reported"].boolean()) messages.push_back(name + ": install copy finished. " + release_problem);
            record.set("release_reported", true);
            if (!record["verified"].boolean()) {
                end_wait(record);
                record.erase("stalled");
                record.set("verified", true);
            }
            const uint64_t ms = waited(record);
            InstallTaskProgress shown{InstallTaskState::Pending, N_("Finalizing installation..."), 99, progress.done, progress.total};
            if (release_stalled || ms >= kInstallVerifyTimeoutMs) {
                const std::string message = release_stall_message(record, release_problem);
                if (!release_stalled) {
                    record.set("release_stalled", true);
                    downloads().set_install_status(path, verified ? DownloadInstallState::Installed : DownloadInstallState::Unverified, message);
                    messages.push_back(message);
                    LOG("installer: task %d not released after %llu ms; kept %s", task, (unsigned long long)ms, path.c_str());
                }
                shown.message = message;
                shown.attention = InstallAttention::ReleaseStalled;
            }
            update_install_progress(path, shown);
            remaining.push(record);
            continue;
        }
        g_waits.erase(path);
        const bool unverified = expected.empty() && !written;
        const auto cat = catalog();
        const bool remove_pkg = !unverified && cat && cat->config().delete_pkg_after_install;
        if (remove_pkg) to_delete.emplace_back(path, name);
        const std::string message = unverified ? Tf("{1}: install copy completed; version could not be verified. PKG kept.", {name}) :
            remove_pkg ? Tf("{1} installed. Downloaded PKG deleted.", {name}) : Tf("{1} installed. Downloaded PKG kept.", {name});
        downloads().set_install_status(path, unverified ? DownloadInstallState::Unverified : DownloadInstallState::Installed, message);
        update_install_progress(path, unverified ? InstallTaskProgress{InstallTaskState::Unknown, message} :
            InstallTaskProgress{InstallTaskState::Complete, message, 100, progress.done, progress.total});
        messages.push_back(message);
        LOG("installer: task %lld completed, PKG kept %s", (long long)pending["task"].integer(), path.c_str());
    }
    if (remaining.dump() != g_pending.dump()) { g_pending = remaining; save_pending(); lib::request_redraw(); }
    for (const auto& [path, name] : to_delete) {
        std::string problem;
        if (delete_downloaded_package(path, problem)) {
            LOG("installer: deleted %s after a verified install", path.c_str());
        } else {
            LOG("installer: could not delete %s after install: %s", path.c_str(), problem.c_str());
            messages.push_back(Tf("{1} installed, but its PKG could not be deleted: {2}", {name, T(problem)}));
        }
    }
    return messages;
}

bool recheck_installation(const std::string& path, std::string& message) {
    load_pending();
    bool found = false;
    for (auto& record : g_pending.items()) {
        if (record["path"].str() != path) continue;
        found = true;
        record.erase("stalled");
        record.erase("release_stalled");
        record.erase("waited_ms");
    }
    if (!found) {
        message = N_("No install is waiting on this PKG.");
        return false;
    }
    g_waits.erase(path);
    save_pending();
    const auto notices = installer_tick(true);
    if (!installation_uses_file(path)) {
        message = notices.empty() ? N_("The install task was released.") : notices.back();
        return true;
    }
    const auto progress = installation_progress(path);
    if (progress.state == InstallTaskState::Failed) message = progress.message;
    else message = N_("Checking again. The PKG stays protected until the console confirms the install.");
    return true;
}

bool abandon_installation(const std::string& path, bool forget_unreleased, std::string& message) {
    load_pending();
    lib::Json remaining = lib::Json::array();
    bool found = false, done = false;
    for (const auto& record : g_pending.items()) {
        if (found || record["path"].str() != path) { remaining.push(record); continue; }
        found = true;
        const std::string name = record["name"].str();
        const bool failed = record["failed"].boolean() || record["start_failed"].boolean();
        if (!failed && !record["stalled"].boolean() && !record["release_stalled"].boolean()) {
            message = Tf("{1} is still installing. Wait for it to finish.", {name});
            remaining.push(record); continue;
        }
        const int32_t task = (int32_t)record["task"].integer(-1);
        const bool verified = record["verified"].boolean() && !record["version"].str().empty();
        std::string problem;
        const bool copied = !failed && content::backend().query_task(task).state == InstallTaskState::Complete;
        const bool released = content::backend().release_task(task, !copied, problem);
        if (!released && !forget_unreleased) {
            message = Tf("{1}: {2} Remove its entry from Notifications > Downloads on the console and try again, "
                         "or choose Forget install task once it is gone.", {name, problem});
            remaining.push(record); continue;
        }
        done = true;
        g_waits.erase(path);
        const std::string task_text = released ? T("Install task released.") :
            T("The console did not confirm releasing the task; it is no longer tracked.");
        if (verified) {
            message = Tf("{1} is installed. {2} Downloaded PKG kept.", {name, task_text});
            downloads().set_install_status(path, DownloadInstallState::Installed, message);
            update_install_progress(path, {InstallTaskState::Complete, message, 100});
        } else if (failed) {
            message = Tf("{1}: installation failed. {2} Downloaded PKG kept; retry Install.", {name, task_text});
            downloads().set_install_status(path, DownloadInstallState::Failed, message);
            update_install_progress(path, {InstallTaskState::Failed, message});
        } else {
            message = Tf("{1}: stopped waiting. The installation was not verified. {2} Downloaded PKG kept; retry Install.",
                         {name, task_text});
            downloads().set_install_status(path, DownloadInstallState::Unverified, message);
            update_install_progress(path, {InstallTaskState::Unknown, message});
        }
        LOG("installer: task %d %s by the user (%s); kept %s", task, released ? "released" : "forgotten",
            verified ? "verified" : failed ? "failed" : "unverified", path.c_str());
    }
    if (!found) message = N_("No install is waiting on this PKG.");
    if (done) { g_pending = remaining; save_pending(); lib::request_redraw(); }
    return done;
}

std::string package_file_name(const Item& item) {
    std::string name;
    for (char c : item.name)
        if (c != '/' && c != '\0') name += c;
    if (name.size() > 200) name.resize(200);
    std::string id = item.title_id;
    for (char& c : id)
        if (!isalnum((unsigned char)c) && c != '-' && c != '_') c = '_';
    return "[" + id + "] " + name + ".pkg";
}

bool own_package_file_name(const std::string& file) {
    std::string name = file;
    if (lib::ends_with(name, ".part")) name.resize(name.size() - strlen(".part"));
    if (!lib::ends_with(name, ".pkg") || name.size() < 4 + 5 || name[0] != '[') return false;
    const size_t close = name.find(']');
    if (close == std::string::npos || close < 2 || close > 40 || close + 2 >= name.size() - 4 || name[close + 1] != ' ')
        return false;
    for (size_t i = 1; i < close; ++i) {
        const unsigned char c = (unsigned char)name[i];
        if (!isalnum(c) && c != '-' && c != '_') return false;
    }
    return true;
}

std::string package_file_name(const Item& item, const std::string& folder) {
    std::string name = package_file_name(item);
    std::string console = console_download_path();
    if (lib::ends_with(console, "/")) console.pop_back();
    std::string at = folder;
    if (lib::ends_with(at, "/")) at.pop_back();
    if (at == console) return name;
    for (char& c : name)
        if (c == '\\' || c == ':' || c == '*' || c == '?' || c == '"' || c == '<' || c == '>' || c == '|' ||
            (unsigned char)c < 32)
            c = '_';
    return name;
}


std::string package_path(const Item& item) {
    std::string dir = catalog()->config().download_path;
    if (dir.empty()) return "";
    if (!lib::ends_with(dir, "/")) dir += "/";
    return dir + package_file_name(item, dir);
}


std::string install_problem(const std::string& file, const Item& item) {
    if (std::string self = self_install_problem(file, item); !self.empty()) return self;
    if (installation_uses_file(file)) return T("This PKG is already being installed.");
    if (!lib::ends_with(lib::lower(file), ".pkg") || Downloads::file_state(item, file) != Downloads::FileState::Complete)
        return T("This download is incomplete or is not a package. Delete its download files and download it again.");
    return "";
}

std::string self_install_problem(const std::string& source, const Item& item) {
    const content::Backend& backend = content::backend();
    const char* kSelf = backend.self_title_id();
    bool self = item.title_id == kSelf;
    if (!self && !source.empty() && !lib::is_web_url(source)) {
        PackageHeader header;
        self = read_package_header(source, header) && header.content_id.find(std::string("-") + kSelf + "_") != std::string::npos;
    }
    if (!self) return "";
    LOG("installer: refused to install PKG Manager's own package %s", source.c_str());
    return std::string("PKG Manager cannot install its own update while it is running. Close PKG Manager, then install the PKG from ") +
           backend.strings().installer_menu + ".";
}

bool read_package_header(const std::string& source, PackageHeader& out) {
    std::string bytes;
    if (lib::is_web_url(source)) {
        lib::HttpRequest request = lib::make_request(lib::Fetch::Probe, source);
        request.headers.emplace_back("Range", "bytes=0-127");
        const std::string temp = lib::join_path(pal::storage().data_root(), "header-probe");
        lib::remove_file(temp + ".part");
        const lib::HttpResponse r =
            lib::http_download(request, temp, [](uint64_t done, uint64_t) { return done < 0x80; }, true);
        out.final_url = r.final_url;
        if (!lib::read_file(temp + ".part", bytes, 1 << 20) || bytes.empty()) lib::read_file(temp, bytes, 1 << 20);
        lib::remove_file(temp + ".part");
        lib::remove_file(temp);
        if (bytes.size() < 0x80) return false;
    } else {
        FILE* f = lib::open_file(source, "rb");
        if (!f) return false;
        char buf[0x80];
        const size_t n = fread(buf, 1, sizeof buf, f);
        fclose(f);
        bytes.assign(buf, n);
    }
    return content::backend().parse_package_header(bytes, out);
}

namespace {
struct UsbFacts {
    uint64_t size = 0;
    bool read = false;
    std::string content_id, name, version;
};
std::mutex g_usb_facts_mutex;
std::map<std::string, UsbFacts> g_usb_facts;
}

std::vector<UsbPackage> find_usb_packages(const std::shared_ptr<Catalog>& list) {
    constexpr size_t kMaxPackages = 500;
    std::vector<UsbPackage> found;
    const std::vector<std::string> drives = connected_usb_drives();
    for (const auto& drive : drives) {
        for (const std::string& folder : {drive, lib::join_path(drive, "packages")}) {
            std::vector<lib::DirEntry> entries;
            if (!lib::list_dir(folder, entries, false)) continue;
            for (const auto& entry : entries) {
                if (found.size() >= kMaxPackages) break;
                if (entry.is_dir || entry.name.empty() || entry.name[0] == '.' ||
                    !lib::ends_with(lib::lower(entry.name), ".pkg"))
                    continue;
                const std::string path = lib::join_path(folder, entry.name);
                const uint64_t size = lib::file_size(path);
                // What the package says of itself, read once per file and size: the Downloads tab asks every
                // few seconds.
                UsbFacts facts;
                {
                    std::lock_guard<std::mutex> l(g_usb_facts_mutex);
                    auto known = g_usb_facts.find(path);
                    if (known != g_usb_facts.end() && known->second.size == size) facts = known->second;
                }
                if (facts.size != size || !facts.read) {
                    facts = UsbFacts();
                    facts.size = size;
                    facts.read = true;
                    PackageHeader header;
                    if (read_package_header(path, header) && header.content_id.size() == 36) {
                        facts.content_id = header.content_id;
                        std::string sfo;
                        content::backend().read_package_sfo(path, sfo);
                        facts.name = lib::trim(sfo_string(sfo, "TITLE"));
                        facts.version = sfo_string(sfo, "APP_VER");
                    } else {
                        LOG("usb packages: %s is not a PS3 package", path.c_str());
                    }
                    std::lock_guard<std::mutex> l(g_usb_facts_mutex);
                    if (g_usb_facts.size() > 2000) g_usb_facts.clear();
                    g_usb_facts[path] = facts;
                }
                if (facts.content_id.empty()) continue;
                PackageHeader header;
                header.content_id = facts.content_id;
                UsbPackage package;
                package.path = path;
                for (int c = 0; list && c < (int)Category::Count && !package.from_list; ++c)
                    for (const Item& item : list->items((Category)c))
                        if (item.content_id == header.content_id) {
                            package.item = item;
                            package.from_list = true;
                            break;
                        }
                Item& item = package.item;
                item.content_id = header.content_id;
                item.title_id = header.content_id.substr(7, 9);
                item.size = size;
                item.size_exact = true;
                if (!package.from_list) {
                    item.name = facts.name;
                    if (item.name.empty()) item.name = entry.name.substr(0, entry.name.size() - 4);
                    item.version = facts.version;
                }
                for (const auto& at : drives)
                    for (const char* extension : {".rap", ".RAP"})
                        if (lib::file_exists(lib::join_path(lib::join_path(at, "exdata"), header.content_id + extension)))
                            package.licence_on_usb = true;
                found.push_back(std::move(package));
            }
        }
    }
    std::sort(found.begin(), found.end(), [](const UsbPackage& a, const UsbPackage& b) {
        return lib::lower(a.item.name) < lib::lower(b.item.name);
    });
    LOG("usb packages: %d found on %d drive(s)", (int)found.size(), (int)drives.size());
    return found;
}

bool is_package_file(const std::string& path) {
    FILE* f = lib::open_file(path, "rb");
    if (!f) return false;
    unsigned char magic[4] = {};
    const bool ok = fread(magic, 1, 4, f) == 4 && memcmp(magic, content::backend().package_magic(), 4) == 0;
    fclose(f);
    return ok;
}

}
