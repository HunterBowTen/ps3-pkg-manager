#include "store/downloads.h"

#include <pthread.h>

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <cstring>
#include <set>
#include <mutex>
#include <thread>
#include <time.h>

#include "core/fs.h"
#include "core/sha256.h"
#include "core/log.h"
#include "core/text.h"
#include "core/usb_ext.h"
#include "core/worker.h"
#include "net/http.h"
#include "content/api/backend.h"
#include "pal/services.h"
#include "store/disc_image.h"
#include "store/image_jobs.h"
#include "store/installer.h"
#include "core/i18n.h"
#include "core/redraw.h"
#include "net/client.h"
#include "net/retry.h"
#include "net/url.h"

namespace store {

using lib::T;
using lib::Tf;

namespace {

std::mutex g_lock;
std::condition_variable g_wake;
std::vector<Job> g_jobs;
bool g_thread_started = false;
bool g_running = false;
std::atomic<bool> g_stopping{false};
std::atomic<bool> g_cancel_current{false}, g_pause_current{false};
bool g_held = false;
std::string g_current_url;
uint64_t g_overtaker = 0;
std::atomic<bool> g_give_way_wanted{false};
std::atomic<uint64_t> g_give_way_since{0};
std::deque<uint64_t> g_finished;
uint64_t g_next_id = 1;
std::atomic<uint64_t> g_revision{1};
lib::Json g_cleared = lib::Json::object();
std::string g_cleared_file;
std::string g_queue_file, g_queue_saved;

const char kInterrupted[] = N_("Interrupted when PKG Manager closed. Resume to continue from where it stopped.");
constexpr size_t kMaxSavedJobs = 512;
constexpr size_t kMaxSavedText = 8192;

void load_cleared() {
    const std::string path = lib::join_path(pal::storage().data_root(), "cleared-downloads.json");
    if (path == g_cleared_file) return;
    g_cleared_file = path;
    std::string text;
    bool ok = false;
    g_cleared = lib::read_file(path, text, 1 << 20) ? lib::Json::parse(text, &ok) : lib::Json();
    if (!ok || !g_cleared.is_object()) g_cleared = lib::Json::object();
}

void show_file(const std::string& path) {
    load_cleared();
    bool changed = false;
    for (const auto& file : {path, path + ".part"}) {
        if (g_cleared.has(file)) { g_cleared.erase(file); changed = true; }
    }
    if (changed) lib::write_file_atomic(g_cleared_file, g_cleared.dump());
}

Job* by_id(uint64_t id) {
    for (auto& j : g_jobs)
        if (j.id == id) return &j;
    return nullptr;
}

bool active_state(JobState s) { return s == JobState::Queued || s == JobState::Downloading; }
bool live_state(JobState s) { return active_state(s) || s == JobState::Paused; }

Job* find(const std::string& url) {
    for (auto& j : g_jobs)
        if (j.item.url == url && active_state(j.state)) return &j;
    return nullptr;
}

Job* find_live(const std::string& url) {
    for (auto& j : g_jobs)
        if (j.item.url == url && live_state(j.state)) return &j;
    return nullptr;
}

std::string missing_destination(const std::string& path) {
    return Tf("{1} is not connected. Reconnect it, then resume: this download stays on that drive.",
              {destination_label(path)});
}

}

const char* const kDriveMissing = "drive missing";

std::string job_message(const Job& job) {
    if (job.message == kDriveMissing) return missing_destination(job.path);
    return T(job.message);
}

namespace {

bool checksum_matches(const Item& item, const std::string& path) {
    const std::string& expected = item.details().sha256;
    if (expected.empty()) return true;
    const std::string actual = item.disc_image() ? image_jobs::sha256_of(path) : lib::sha256_file(path);
    if (actual.empty()) {
        LOG("downloads: %s: could not read %s to check its SHA-256; keeping it unchecked", item.title_id.c_str(),
            path.c_str());
        return true;
    }
    if (lib::iequals(actual, expected)) return true;
    LOG("downloads: %s: SHA-256 %s, the list says %s", item.title_id.c_str(), actual.c_str(), expected.c_str());
    return false;
}

lib::Json item_json(const Item& item) {
    lib::Json j = lib::Json::object();
    j.set("url", item.url);
    j.set("title_id", item.title_id);
    j.set("content_id", item.content_id);
    j.set("rap", item.rap);
    const ItemDetails& d = item.details();
    j.set("rap_url", d.rap_url);
    j.set("name", item.name);
    j.set("region", item.region);
    j.set("version", item.version);
    j.set("release", item.release);
    j.set("min_fw", item.min_fw);
    j.set("cover_url", item.cover_url);
    j.set("release_date", d.release_date);
    j.set("release_date_scope", d.release_date_scope);
    j.set("latest_release_date", d.latest_release_date);
    j.set("description", d.description);
    j.set("developer", d.developer);
    j.set("publisher", d.publisher);
    j.set("genres", d.genres);
    j.set("players", d.players);
    j.set("languages", d.languages);
    j.set("rating", d.rating);
    j.set("metadata_source", d.metadata_source);
    j.set("homebrew_category", d.homebrew_category);
    j.set("github_repo", d.github_repo);
    j.set("github_asset", d.github_asset);
    j.set("sha256", d.sha256);
    j.set("sha256_decrypted", d.sha256_decrypted);
    j.set("dkey", d.dkey);
    j.set("dkey_url", d.dkey_url);
    j.set("package_version", d.package_version);
    if (item.disc_image()) j.set("format", item.format == Format::Zip ? "zip" : "iso");
    if (d.console_only) j.set("console_only", true);
    j.set("size", (int64_t)item.size);
    if (!item.size_exact) j.set("size_exact", false);
    j.set("category", (int)item.category);
    return j;
}

bool plain_text(const std::string& s) {
    for (unsigned char c : s)
        if (c < 0x20 && c != '\n' && c != '\t') return false;
    return true;
}

const char* item_from_json(const lib::Json& j, Item& item) {
    if (!j.is_object()) return "no title details";
    const auto text = [&](const char* key, std::string& out) {
        out = j[key].str();
        if (out.size() > kMaxSavedText) out.resize(lib::utf8_prefix(out, kMaxSavedText / 4));
        return plain_text(out);
    };
    bool ok = text("url", item.url);
    ok = text("title_id", item.title_id) && ok;
    ok = text("content_id", item.content_id) && ok;
    ok = text("rap", item.rap) && ok;
    ok = text("name", item.name) && ok;
    ok = text("region", item.region) && ok;
    ok = text("version", item.version) && ok;
    ok = text("release", item.release) && ok;
    ok = text("min_fw", item.min_fw) && ok;
    ok = text("cover_url", item.cover_url) && ok;
    struct DetailField {
        const char* key;
        std::string ItemDetails::*field;
    };
    for (const DetailField& f : {DetailField{"rap_url", &ItemDetails::rap_url},
                                 DetailField{"release_date", &ItemDetails::release_date},
                                 DetailField{"release_date_scope", &ItemDetails::release_date_scope},
                                 DetailField{"latest_release_date", &ItemDetails::latest_release_date},
                                 DetailField{"description", &ItemDetails::description},
                                 DetailField{"developer", &ItemDetails::developer},
                                 DetailField{"publisher", &ItemDetails::publisher},
                                 DetailField{"genres", &ItemDetails::genres},
                                 DetailField{"players", &ItemDetails::players},
                                 DetailField{"languages", &ItemDetails::languages},
                                 DetailField{"rating", &ItemDetails::rating},
                                 DetailField{"metadata_source", &ItemDetails::metadata_source},
                                 DetailField{"homebrew_category", &ItemDetails::homebrew_category},
                                 DetailField{"github_repo", &ItemDetails::github_repo},
                                 DetailField{"github_asset", &ItemDetails::github_asset},
                                 DetailField{"sha256", &ItemDetails::sha256},
                                 DetailField{"sha256_decrypted", &ItemDetails::sha256_decrypted},
                                 DetailField{"dkey", &ItemDetails::dkey},
                                 DetailField{"dkey_url", &ItemDetails::dkey_url},
                                 DetailField{"package_version", &ItemDetails::package_version}}) {
        std::string value;
        ok = text(f.key, value) && ok;
        if (!value.empty()) item.edit_details().*f.field = std::move(value);
    }
    if (j["console_only"].boolean(false)) item.edit_details().console_only = true;
    const std::string format = j["format"].str();
    item.format = format == "iso" ? Format::Iso : format == "zip" ? Format::Zip : Format::Pkg;
    if (!ok) return "control characters in the title's details";
    if (!lib::is_web_url(item.url) || item.url.size() < 10 ||
        item.url.size() > 4096 || item.url.find_first_of(" \n\t") != std::string::npos)
        return "not an http(s) address";
    if (item.title_id.empty() || item.title_id.size() > 32 || item.title_id.find_first_of("/\\\n\t") != std::string::npos)
        return "no usable title ID";
    if (item.name.empty() || item.name.find('\n') != std::string::npos) return "no title name";
    const int64_t size = j["size"].integer(-1), category = j["category"].integer(-1);
    if (size < 0) return "no valid size";
    if (category < 0 || category >= (int64_t)Category::Count) return "unknown category";
    item.size = (uint64_t)size;
    item.size_exact = j["size_exact"].boolean(true);
    item.category = (Category)category;
    return nullptr;
}

bool valid_destination(const std::string& path, const Item& item) {
    if (item.disc_image()) {
        std::vector<std::string> roots{console_download_path()};
        for (const auto& slot : pal::storage().removable_roots()) roots.push_back(slot + "/");
        for (const auto& root : roots) {
            const std::string folder = image_dir(item, root);
            if (path == folder + image_file_name(item, folder)) return true;
        }
        return false;
    }
    const std::string folder = lib::parent_dir(path) + "/";
    if (path != folder + package_file_name(item, folder)) return false;
    if (folder == console_download_path()) return true;
    for (const auto& slot : pal::storage().removable_roots())
        if (folder == slot + "/") return true;
    return false;
}

std::mutex g_save_lock;
std::mutex g_file_lock;
std::string g_save_pending;
std::string g_save_path;
bool g_save_scheduled = false;

void write_pending_queue() {
    std::lock_guard<std::mutex> file(g_file_lock);
    std::string text, path;
    {
        std::lock_guard<std::mutex> l(g_save_lock);
        g_save_scheduled = false;
        if (g_save_pending.empty()) return;
        text = std::move(g_save_pending);
        g_save_pending.clear();
        path = g_save_path;
    }
    if (lib::write_file_atomic(path, text)) return;
    LOG("downloads: could not save the queue to %s", path.c_str());
    std::lock_guard<std::mutex> l(g_lock);
    g_queue_saved.clear();
}

void save_queue() {
    if (g_queue_file.empty()) return;
    lib::Json list = lib::Json::array();
    for (const auto& job : g_jobs) {
        if (!live_state(job.state)) continue;
        lib::Json entry = lib::Json::object();
        entry.set("state", job.state == JobState::Queued ? "queued" : job.state == JobState::Paused ? "paused" : "active");
        entry.set("path", job.path);
        entry.set("total", (int64_t)job.total);
        entry.set("done", (int64_t)job.done);
        entry.set("item", item_json(job.item));
        list.push(entry);
    }
    lib::Json root = lib::Json::object();
    root.set("version", 1);
    root.set("jobs", list);
    std::string text = root.dump();
    if (text == g_queue_saved) return;
    g_queue_saved = text;
    std::lock_guard<std::mutex> s(g_save_lock);
    g_save_path = g_queue_file;
    g_save_pending = std::move(text);
    if (g_save_scheduled) return;
    g_save_scheduled = true;
    lib::run_async(write_pending_queue, 3);
}

void changed() {
    ++g_revision;
    save_queue();
}

void refresh_give_way() {
    const bool want = g_overtaker && give_way(g_jobs, g_overtaker);
    if (!want) g_overtaker = 0;
    if (want && !g_give_way_wanted) g_give_way_since = pal::clock().now_ms();
    g_give_way_wanted = want;
}

bool give_way_due() {
    return g_give_way_wanted && pal::clock().now_ms() - g_give_way_since.load() >= kGiveWayDelayMs;
}

void run_one(uint64_t id) {
    Item item;
    std::string path;
    bool licence_ready = false;
    std::string licence_message;
    {
        std::lock_guard<std::mutex> l(g_lock);
        Job* job = by_id(id);
        if (g_held || !job || job->state != JobState::Queued) return;
        if (next_queued(g_jobs) != id) return;
        item = job->item;
        path = job->path;
        licence_ready = job->licence_ready;
        licence_message = job->licence_message;
        if (!destination_available(path)) {
            job->state = JobState::Paused;
            job->message = kDriveMissing;
            LOG("downloads: %s waits: %s is not connected", item.title_id.c_str(), destination_name(path).c_str());
            changed();
            lib::request_redraw();
            return;
        }
        job->state = JobState::Downloading;
        job->message.clear();
        job->retry_at_ms = 0;
        g_cancel_current = false;
        g_pause_current = false;
        g_overtaker = 0;
        g_give_way_wanted = false;
        g_current_url = item.url;
        changed();
    }
    lib::make_dirs(lib::parent_dir(path));
    const bool image = item.disc_image(), zipped = item.format == Format::Zip;
    const std::string target = zipped ? image_zip_path(path) : path;
    const uint64_t split = image && content::backend().on_fat32_drive(path) ? kImagePartSize : 0;
    const uint64_t saved_before = lib::http_partial_bytes(target);
    LOG("downloads: %s (%s)", item.title_id.c_str(), lib::format_bytes(item.size).c_str());

    content::LicenseResult licence{true, licence_message};
    if (!licence_ready && !image) {
        licence = content::backend().prepare_license(item);
        if (licence.ok) {
            std::lock_guard<std::mutex> l(g_lock);
            if (Job* job = by_id(id)) {
                job->licence_ready = true;
                job->licence_message = licence.message;
            }
        }
    }
    if (!licence.ok) {
        LOG("downloads: %s not started: %s", item.title_id.c_str(), licence.message.c_str());
        std::lock_guard<std::mutex> l(g_lock);
        g_current_url.clear();
        if (Job* job = by_id(id)) {
            job->state = JobState::Failed;
            job->message = licence.message;
            changed();
        }
        lib::request_redraw();
        return;
    }

    const bool zip_ready = zipped && image_exists(target);
    image_jobs::ZipPlan plan;
    if (zipped && !zip_ready) {
        plan = image_jobs::probe_zip(item, configured_headers(), [] { return g_cancel_current || g_pause_current || g_stopping; });
        if (!plan.problem.empty()) {
            LOG("downloads: %s not started: %s", item.title_id.c_str(), plan.problem.c_str());
            std::lock_guard<std::mutex> l(g_lock);
            g_current_url.clear();
            if (Job* job = by_id(id)) {
                job->state = JobState::Failed;
                job->message = plan.problem;
                changed();
            }
            lib::request_redraw();
            return;
        }
    }

    lib::HttpRequest request = lib::make_request(lib::Fetch::Package, item.url);
    request.scoped_headers = configured_headers();
    uint64_t last_ms = pal::clock().now_ms(), last_bytes = 0;
    uint64_t first_ms = 0, latest_ms = 0, first_bytes = 0, latest_bytes = 0;
    double speed = 0;
    uint64_t seen_total = 0;
    bool first = true;
    std::atomic<bool> gave_way{false};
    const auto keep_going = [&] {
        if (g_cancel_current || g_pause_current || g_stopping) return false;
        if (give_way_due()) {
            gave_way = true;
            return false;
        }
        return true;
    };
    request.stop = [&keep_going] { return !keep_going(); };
    constexpr int connections = 4;
    const bool in_order = lib::usb_ext::handles(path);
    lib::HttpResponse r;
    if (zip_ready) r.status = 200;
    else r = lib::http_download_parallel(
        request, target,
        [&](uint64_t done, uint64_t total) {
            const uint64_t now = pal::clock().now_ms();
            latest_ms = now;
            latest_bytes = done;
            if (total) seen_total = total;
            if (first) {
                first_ms = now;
                first_bytes = done;
                first = false;
                last_bytes = done;
                last_ms = now;
            }
            if (now - last_ms >= 500) {
                const double instant = (double)(done - last_bytes) * 1000.0 / (double)(now - last_ms);
                speed = speed == 0 ? instant : speed * 0.75 + instant * 0.25;
                last_ms = now;
                last_bytes = done;
                std::lock_guard<std::mutex> l(g_lock);
                Job* jp = by_id(id);
                if (!jp) return keep_going();
                Job& j = *jp;
                j.done = done;
                j.total = total ? total : item.size;
                j.speed = speed;
                lib::request_redraw();
            }
            return keep_going();
        },
        connections, in_order,
        [&](uint64_t remaining, uint64_t total, std::string& error) {
            if (!split && content::backend().on_fat32_drive(path) && total > kFat32MaxFile) {
                error = Tf("{1} is {2}: a FAT32 USB drive cannot hold a file of 4 GB or more. Download it to the console, "
                           "or to an exFAT or NTFS drive.", {item.name, lib::format_bytes(total)});
                return false;
            }
            const StorageCheck check = destination_storage(path, remaining + (zipped ? plan.unpacked : 0));
            if (check.verdict == StorageVerdict::Unknown) {
                LOG("downloads: free space on %s is not reported; continuing with %s (%s to save)", destination_name(path).c_str(),
                    item.title_id.c_str(), total ? lib::format_bytes(remaining).c_str() : "an unknown size");
                return true;
            }
            if (check.verdict == StorageVerdict::Enough) return true;
            error = storage_problem(check, path);
            return false;
        }, split);

    {
        const uint64_t ms = latest_ms > first_ms ? latest_ms - first_ms : 0;
        const uint64_t bytes = latest_bytes > first_bytes ? latest_bytes - first_bytes : 0;
        if (ms > 0)
            LOG("downloads: %s attempt: %llu KB in %llu ms, %llu KB/s, %d connection(s)", item.title_id.c_str(),
                (unsigned long long)(bytes / 1024), (unsigned long long)ms, (unsigned long long)(bytes * 1000 / 1024 / ms),
                in_order ? 1 : connections);
    }
    const bool is_package = r.ok() && (image || is_package_file(path));
    const uint64_t got = r.ok() ? (image ? image_size(target) : lib::file_size(path)) : 0;
    const bool size_ok = !item.size || !item.size_exact || got == item.size;
    const bool checksum_ok = !is_package || !size_ok || checksum_matches(item, target);
    std::string image_problem, image_note;
    bool image_stopped = false;
    if (image && is_package && size_ok && checksum_ok) {
        image_jobs::UnpackResult unpacked;
        if (zipped) {
            if (!plan.known) plan = image_jobs::read_zip(target, item);
            const StorageCheck room = plan.known ? destination_storage(path, plan.unpacked) : StorageCheck{};
            if (!plan.known) {
                image_problem = plan.problem;
                image_jobs::remove_zip(path);
            } else if (room.verdict == StorageVerdict::Insufficient) {
                image_problem = storage_problem(room, path);
            } else {
                {
                    std::lock_guard<std::mutex> l(g_lock);
                    if (Job* job = by_id(id)) {
                        job->unpacking = true;
                        job->done = 0;
                        job->total = plan.unpacked;
                        job->speed = 0;
                    }
                }
                lib::request_redraw();
                LOG("downloads: %s: unpacking %s (%s)", item.title_id.c_str(), plan.image.name.c_str(),
                    lib::format_bytes(plan.unpacked).c_str());
                uint64_t shown_ms = 0;
                unpacked = image_jobs::unpack_zip(target, path, split, plan, [&](uint64_t done, uint64_t total) {
                    const uint64_t now = pal::clock().now_ms();
                    if (now - shown_ms >= 500) {
                        shown_ms = now;
                        std::lock_guard<std::mutex> l(g_lock);
                        if (Job* job = by_id(id)) job->done = done;
                        lib::request_redraw();
                    }
                    return !(g_cancel_current || g_pause_current || g_stopping);
                });
                if (unpacked.state == image_jobs::Unpacked::Stopped) {
                    image_stopped = true;
                } else if (unpacked.state == image_jobs::Unpacked::Failed) {
                    image_problem = unpacked.problem;
                    LOG("downloads: %s: unpacking failed: %s", item.title_id.c_str(), unpacked.problem.c_str());
                    if (unpacked.problem == T("The zip is damaged.")) image_jobs::remove_zip(path);
                }
            }
        }
        if (image_problem.empty() && !image_stopped) {
            image_problem = image_jobs::header_problem(path, item);
            if (image_problem.empty()) {
                image_note = image_jobs::write_extras(path, item, unpacked.key, configured_headers());
                if (zipped) image_jobs::remove_zip(path);
                content::backend().webman_refresh();
            } else {
                LOG("downloads: %s: %s", item.title_id.c_str(), image_problem.c_str());
                for (const auto& file : image_files(path)) lib::remove_file(file);
            }
        }
    }
    const uint64_t saved = lib::http_partial_bytes(target);
    bool drive_gone = false;
    if (!r.ok() && !r.insufficient_space && !usb_drive_of(path).empty())
        for (int waited = 0; !(drive_gone = !destination_available(path)) && waited < 2000; waited += 250)
            pal::clock().sleep_ms(250);
    std::string full_message;
    if (!r.ok() && r.storage_failed && !drive_gone) {
        const uint64_t size = seen_total ? seen_total : item.size;
        const StorageCheck check = destination_storage(path, size > saved ? size - saved : 1);
        if (check.verdict == StorageVerdict::Insufficient) full_message = storage_problem(check, path);
    }
    const bool may_retry = !drive_gone && full_message.empty() && retryable_download_failure(r);
    std::lock_guard<std::mutex> l(g_lock);
    g_current_url.clear();
    Job* jp = by_id(id);
    if (!jp) return;
    Job& j = *jp;
    j.speed = 0;
    j.unpacking = false;
    if (g_cancel_current) {
        j.state = JobState::Cancelled;
        j.message = N_("Stopped. Downloading it again continues from here.");
    } else if (g_stopping) {
        j.state = JobState::Paused;
        j.message = kInterrupted;
    } else if (g_pause_current) {
        j.state = JobState::Paused;
        j.message = N_("Paused.");
    } else if (drive_gone) {
        j.state = JobState::Paused;
        j.message = kDriveMissing;
        LOG("downloads: %s waits: %s was disconnected", item.title_id.c_str(), destination_name(path).c_str());
    } else if (gave_way && !r.ok()) {
        j.state = JobState::Queued;
        j.message.clear();
        const Job* overtaker = g_overtaker ? by_id(g_overtaker) : nullptr;
        LOG("downloads: %s gives way to %s; %llu bytes saved, it continues from there later", item.title_id.c_str(),
            overtaker ? overtaker->item.title_id.c_str() : "the download moved above it", (unsigned long long)saved);
    } else if (!r.ok()) {
        const int retries = saved > saved_before ? 0 : j.retries;
        j.message = !full_message.empty() ? full_message : r.insufficient_space ? r.error : lib::describe_failure(r);
        const int64_t wait = may_retry ? retry_delay_ms(retries + 1, r, (int64_t)time(nullptr), lib::jitter_random()) : -1;
        if (wait >= 0) {
            j.retries = retries + 1;
            j.state = JobState::Queued;
            j.retry_at_ms = pal::clock().now_ms() + std::max<int64_t>(wait, 1);
            LOG("downloads: %s failed (%s); retry %d of %d in %llu s, from %llu bytes saved", item.title_id.c_str(),
                j.message.c_str(), j.retries, kMaxRetries, (unsigned long long)(wait / 1000), (unsigned long long)saved);
        } else {
            j.state = JobState::Failed;
            if (may_retry) LOG("downloads: %s: no more automatic retries (%d done)", item.title_id.c_str(), retries);
            j.retries = 0;
            LOG("downloads: %s failed: %s", item.title_id.c_str(), j.message.c_str());
        }
    } else if (!is_package) {
        j.state = JobState::Failed;
        const std::string console = content::backend().strings().console_name;
        j.message = console == "PS3" ? N_("The server did not send a PS3 package (the file was removed).")
                                     : "The server did not send a " + console + " package (the file was removed).";
        lib::remove_file(path);
    } else if (item.size && item.size_exact && got != item.size) {
        j.state = JobState::Failed;
        j.message = Tf("The file is {1} but the list says {2}: it may be damaged, or the list out of date. The file was kept.",
                       {lib::format_bytes(got), lib::format_bytes(item.size)});
        LOG("downloads: %s: size %llu, the list says %llu", item.title_id.c_str(), (unsigned long long)got,
            (unsigned long long)item.size);
    } else if (!checksum_ok) {
        j.state = JobState::Failed;
        j.message = N_("The file does not match the list's SHA-256 checksum: it is damaged or was altered, so it was deleted.");
        if (image) {
            for (const auto& file : image_files(path)) lib::remove_file(file);
        } else {
            lib::remove_file(path);
        }
    } else if (image_stopped) {
        j.state = JobState::Paused;
        j.message = N_("Paused.");
    } else if (!image_problem.empty()) {
        j.state = JobState::Failed;
        j.message = image_problem;
    } else {
        j.state = JobState::Done;
        j.retries = 0;
        j.done = j.total = got;
        j.message = image ? image_note : Tf("Downloaded to {1}", {path});
        if (!licence.message.empty()) j.message += ". " + T(licence.message);
        if (r.remote_changed)
            j.message += std::string(j.message.empty() ? "" : " ") +
                         T("(the file had changed on the server, so it was downloaded again from the start)");
        g_finished.push_back(id);
        LOG("downloads: %s done", item.title_id.c_str());
    }
    if (live_state(j.state) || j.state == JobState::Failed || j.state == JobState::Cancelled) {
        if (saved || j.state != JobState::Paused) j.done = j.total ? std::min(saved, j.total) : saved;
    }
    g_overtaker = 0;
    g_give_way_wanted = false;
    changed();
    lib::request_redraw();
}

std::atomic<bool> g_worker_done{false};

void worker() {
    pal::threads().set_background_priority();
    struct Done {
        ~Done() { g_worker_done = true; }
    } done;
    for (;;) {
        uint64_t next = 0;
        {
            std::unique_lock<std::mutex> l(g_lock);
            g_wake.wait(l, [] {
                if (g_stopping) return true;
                if (g_held) return false;
                return next_queued(g_jobs) != 0;
            });
            if (g_stopping) return;
            next = next_queued(g_jobs);
        }
        if (next) run_one(next);
    }
}

}

std::string usb_drive_of(const std::string& path) {
    for (const auto& slot : pal::storage().removable_roots())
        if (lib::starts_with(path, slot + "/")) return slot + "/";
    return "";
}

std::string destination_name(const std::string& path) {
    const std::string drive = lib::usb_ext::describe(path);
    if (!drive.empty()) return drive;
    const auto slots = pal::storage().removable_roots();
    for (size_t i = 0; i < slots.size(); ++i)
        if (lib::starts_with(path, slots[i] + "/")) return "USB drive " + std::to_string(i);
    return "Console";
}

std::string destination_label(const std::string& path) {
    const std::string name = destination_name(path);
    if (lib::starts_with(name, "USB drive "))
        return Tf("USB drive {1}", {lib::replace_all(name.substr(10), ", read-only", std::string(", ") + T("read-only"))});
    return T(name);
}

bool destination_available(const std::string& path) {
    const std::string drive = usb_drive_of(path);
    if (drive.empty()) return true;
    const auto drives = connected_usb_drives();
    return std::find(drives.begin(), drives.end(), drive) != drives.end();
}

StorageCheck check_storage(uint64_t remaining, bool free_known, uint64_t free_bytes) {
    StorageCheck check;
    check.needed = remaining;
    check.available = free_known ? free_bytes : 0;
    if (remaining == 0) {
        check.verdict = StorageVerdict::Enough;
    } else if (!free_known) {
        check.verdict = StorageVerdict::Unknown;
    } else if (free_bytes >= kStorageReserve && free_bytes - kStorageReserve >= remaining) {
        check.verdict = StorageVerdict::Enough;
    } else {
        check.verdict = StorageVerdict::Insufficient;
        check.shortfall = remaining + kStorageReserve - free_bytes;
    }
    return check;
}

StorageCheck destination_storage(const std::string& path, uint64_t remaining) {
    uint64_t free_bytes = 0;
    const bool known = lib::free_space(lib::parent_dir(path), free_bytes);
    return check_storage(remaining, known, free_bytes);
}

std::string storage_problem(const StorageCheck& check, const std::string& path) {
    return Tf("Not enough free space on {1}: {2} still to download, {3} free. Free at least {4}, then retry. The partial "
              "download is kept.",
              {destination_label(path), lib::format_bytes(check.needed), lib::format_bytes(check.available),
               lib::format_bytes(check.shortfall)});
}

bool retryable_download_failure(const lib::HttpResponse& r) {
    if (r.ok() || r.insufficient_space || r.storage_failed) return false;
    if (r.status > 0) return lib::retryable_status(r.status);
    for (const char* lasting : {"Cancelled.", lib::kHttpStopped, "PKG Manager is closing.", "Too many redirects.",
                                "Invalid address.", "HTTPS is not available in the host build.",
                                "The address is not a valid http:// or https:// URL.",
                                "The server sent an invalid resume range. The partial file was kept."})
        if (r.error == lasting) return false;
    return !lib::starts_with(r.error, "Could not create the request") && !lib::http_aborting();
}

const lib::RetryPolicy kDownloadRetry = [] {
    lib::RetryPolicy p;
    p.attempts = kMaxRetries + 1;
    p.base_ms = 40 * 1000;
    p.cap_ms = 5 * 60 * 1000;
    p.max_retry_after_s = 60 * 60;
    return p;
}();

int64_t retry_delay_ms(int retry, const lib::HttpResponse& r, int64_t now_unix, uint64_t random) {
    return lib::retry_wait_ms(kDownloadRetry, "GET", r, retry + 1, now_unix, random);
}

bool move_job(std::vector<Job>& jobs, const std::string& url, int direction, bool* overtook) {
    if (overtook) *overtook = false;
    if (direction != -1 && direction != 1) return false;
    const auto waiting = [](const Job& j) { return j.state == JobState::Queued || j.state == JobState::Paused; };
    size_t i = 0;
    while (i < jobs.size() && !(jobs[i].item.url == url && waiting(jobs[i]))) ++i;
    if (i == jobs.size()) return false;
    long k = (long)i + direction;
    while (k >= 0 && k < (long)jobs.size() && !waiting(jobs[k]) && jobs[k].state != JobState::Downloading) k += direction;
    if (k < 0 || k >= (long)jobs.size()) return false;
    if (overtook)
        *overtook = direction < 0 && jobs[i].state == JobState::Queued && jobs[k].state == JobState::Downloading;
    std::swap(jobs[i], jobs[k]);
    return true;
}

uint64_t next_queued(const std::vector<Job>& jobs) {
    for (const auto& j : jobs)
        if (j.state == JobState::Queued && !j.retry_at_ms) return j.id;
    return 0;
}

bool give_way(const std::vector<Job>& jobs, uint64_t overtaker) {
    if (!overtaker) return false;
    bool above = false;
    for (const auto& j : jobs) {
        if (j.id == overtaker) {
            if (j.state != JobState::Queued || j.retry_at_ms) return false;
            above = true;
        } else if (j.state == JobState::Downloading) {
            return above;
        }
    }
    return false;
}

void Downloads::start() {
    std::lock_guard<std::mutex> l(g_lock);
    if (g_running) return;
    g_running = true;
    g_stopping = false;
    g_thread_started = lib::start_thread(worker);
}

void Downloads::hold(bool held) {
    {
        std::lock_guard<std::mutex> l(g_lock);
        g_held = held;
    }
    g_wake.notify_all();
}

void Downloads::request_stop() {
    {
        std::lock_guard<std::mutex> l(g_lock);
        if (g_running) g_stopping = true;
    }
    g_wake.notify_all();
}

void Downloads::stop() {
    bool running;
    {
        std::lock_guard<std::mutex> l(g_lock);
        running = g_running;
        if (running) g_stopping = true;
    }
    if (running) {
        g_wake.notify_all();
        for (int waited = 0; !g_worker_done && waited < 3000; waited += 10) pal::clock().sleep_ms(10);
        if (!g_worker_done) LOG("downloads: still stopping after 3 s: not waited for");
        g_thread_started = false;
        g_running = false;
    }
    write_pending_queue();
}

void Downloads::restore() {
    {
        std::lock_guard<std::mutex> l(g_lock);
        g_queue_file = lib::join_path(pal::storage().data_root(), "download-queue.json");
        g_queue_saved.clear();
        std::string text;
        bool ok = false;
        lib::Json root = lib::read_file(g_queue_file, text, 8 << 20) ? lib::Json::parse(text, &ok) : lib::Json();
        if (text.empty()) {
            std::string copy;
            bool copy_ok = false;
            const lib::Json saved = lib::read_file(g_queue_file + ".tmp", copy, 8 << 20) ? lib::Json::parse(copy, &copy_ok)
                                                                                        : lib::Json();
            if (copy_ok && saved.is_object() && saved["version"].integer() == 1 && saved["jobs"].is_array()) {
                LOG("downloads: the saved queue was restored from its last copy");
                lib::rename_file(g_queue_file + ".tmp", g_queue_file);
                root = saved;
                text = copy;
                ok = true;
            }
        }
        if (!text.empty() && (!ok || !root.is_object() || root["version"].integer() != 1 || !root["jobs"].is_array())) {
            LOG("downloads: the saved queue is not readable; set aside as %s.bad", g_queue_file.c_str());
            lib::remove_file(g_queue_file + ".bad");
            lib::rename_file(g_queue_file, g_queue_file + ".bad");
        } else if (ok) {
            size_t restored = 0, dropped = 0;
            std::set<std::string> paths;
            for (const auto& job : g_jobs) paths.insert(job.path);
            for (const auto& entry : root["jobs"].items()) {
                if (restored >= kMaxSavedJobs) { ++dropped; continue; }
                Job job;
                const std::string state = entry["state"].str();
                const char* why = !entry.is_object() ? "not an entry" : item_from_json(entry["item"], job.item);
                job.path = entry["path"].str();
                if (!why && state != "queued" && state != "paused" && state != "active") why = "unknown state";
                if (!why && !valid_destination(job.path, job.item)) why = "its destination is not a download folder";
                if (!why && (find_live(job.item.url) || paths.count(job.path))) why = "already in the list";
                if (!why && entry["total"].integer() < 0) why = "no valid size";
                if (why) {
                    ++dropped;
                    LOG("downloads: saved entry %s dropped: %s", lib::file_name(job.path).c_str(), why);
                    continue;
                }
                job.id = g_next_id++;
                job.total = (uint64_t)entry["total"].integer();
                if (!job.total) job.total = job.item.size;
                if (!destination_available(job.path)) {
                    job.state = JobState::Paused;
                    job.message = kDriveMissing;
                    const int64_t noted = entry["done"].integer();
                    job.done = noted > 0 ? (uint64_t)noted : 0;
                    if (job.total && job.done > job.total) job.done = job.total;
                } else {
                    job.done = lib::http_partial_bytes(job.item.format == Format::Zip ? image_zip_path(job.path) : job.path);
                    if (job.total && job.done > job.total) job.done = job.total;
                    if (!job.done && file_state(job.item, job.path) == FileState::Complete) {
                        job.state = JobState::Done;
                        job.done = job.total = job.item.disc_image() ? image_size(job.path) : lib::file_size(job.path);
                        job.message = Tf("Downloaded to {1}", {job.path});
                        g_finished.push_back(job.id);
                    } else if (state == "active") {
                        job.state = JobState::Paused;
                        job.message = kInterrupted;
                    } else if (state == "paused") {
                        job.state = JobState::Paused;
                        job.message = N_("Paused.");
                    } else {
                        job.state = JobState::Queued;
                    }
                }
                paths.insert(job.path);
                show_file(job.path);
                g_jobs.push_back(std::move(job));
                ++restored;
            }
            LOG("downloads: restored %zu saved download(s)%s", restored,
                dropped ? (", dropped " + std::to_string(dropped) + " unusable").c_str() : "");
        }
        changed();
    }
    g_wake.notify_all();
    lib::request_redraw();
}

bool Downloads::add(const Item& item) {
    {
        std::lock_guard<std::mutex> l(g_lock);
        if (Job* existing = find_live(item.url)) {
            if (existing->state != JobState::Paused) return false;
            if (!destination_available(existing->path)) {
                existing->message = kDriveMissing;
                changed();
                return false;
            }
            if (existing->item.details().sha256 != item.details().sha256)
                existing->item.edit_details().sha256 = item.details().sha256;
            existing->state = JobState::Queued;
            existing->message.clear();
            existing->retries = 0;
            existing->retry_at_ms = 0;
        } else {
            auto& config = catalog()->config();
            if (!resolve_download_destination(config, config.download_to_usb ? connected_usb_drives() : std::vector<std::string>{}))
                return false;
            Job j;
            j.id = g_next_id++;
            j.item = item;
            j.path = package_path(item);
            if (installation_uses_file(j.path)) return false;
            show_file(j.path);
            j.total = item.size;
            j.done = 0;
            lib::run_async([id = j.id, path = j.path] {
                const uint64_t saved = lib::http_partial_bytes(path);
                if (!saved) return;
                std::lock_guard<std::mutex> l(g_lock);
                Job* job = by_id(id);
                if (!job || job->state != JobState::Queued || job->done) return;
                job->done = job->total && saved > job->total ? job->total : saved;
                ++g_revision;
                lib::request_redraw();
            }, 3);
            g_jobs.erase(std::remove_if(g_jobs.begin(), g_jobs.end(), [&](const Job& old) {
                return old.item.url == item.url && !live_state(old.state);
            }), g_jobs.end());
            g_finished.erase(std::remove_if(g_finished.begin(), g_finished.end(), [](uint64_t id) { return !by_id(id); }), g_finished.end());
            g_jobs.push_back(std::move(j));
        }
        changed();
    }
    g_wake.notify_all();
    return true;
}

bool Downloads::move(const std::string& url, int direction) {
    std::lock_guard<std::mutex> l(g_lock);
    bool overtook = false;
    if (!move_job(g_jobs, url, direction, &overtook)) return false;
    if (overtook) {
        if (const Job* j = find(url); j && !j->retry_at_ms) {
            g_overtaker = j->id;
            LOG("downloads: %s moved above the running download; it starts in %llu ms if it stays there",
                j->item.title_id.c_str(), (unsigned long long)kGiveWayDelayMs);
        }
    }
    const bool wanted = g_give_way_wanted;
    refresh_give_way();
    if (wanted && !g_give_way_wanted) LOG("downloads: moved back under the running download; it keeps running");
    changed();
    return true;
}

void Downloads::pause(const std::string& url) {
    std::lock_guard<std::mutex> l(g_lock);
    if (g_current_url == url) {
        g_pause_current = true;
        return;
    }
    if (Job* j = find(url)) {
        j->state = JobState::Paused;
        j->message = N_("Paused.");
        j->retries = 0;
        j->retry_at_ms = 0;
        refresh_give_way();
        changed();
    }
}

bool Downloads::resume(const std::string& url, std::string* problem) {
    {
        std::lock_guard<std::mutex> l(g_lock);
        Job* j = find_live(url);
        if (!j) {
            for (auto it = g_jobs.rbegin(); it != g_jobs.rend(); ++it) {
                if (it->item.url == url && (it->state == JobState::Failed || it->state == JobState::Cancelled)) {
                    j = &*it;
                    break;
                }
            }
        }
        if (!j) {
            if (problem) *problem = N_("This download is no longer in the list.");
            return false;
        }
        if (j->state == JobState::Paused || j->state == JobState::Failed || j->state == JobState::Cancelled) {
            if (!destination_available(j->path)) {
                const std::string why = missing_destination(j->path);
                if (j->state == JobState::Paused) j->message = kDriveMissing;
                if (problem) *problem = why;
                changed();
                return false;
            }
            j->state = JobState::Queued;
            j->message.clear();
            j->retries = 0;
            j->retry_at_ms = 0;
            changed();
        }
    }
    g_wake.notify_all();
    return true;
}

void Downloads::cancel(const std::string& url) {
    std::lock_guard<std::mutex> l(g_lock);
    if (g_current_url == url) {
        g_cancel_current = true;
        return;
    }
    if (Job* j = find_live(url)) {
        j->state = JobState::Cancelled;
        j->message = N_("Removed from the queue.");
        j->retries = 0;
        j->retry_at_ms = 0;
        refresh_give_way();
        changed();
    }
}

void Downloads::clear_finished(const std::vector<std::string>& files) {
    std::lock_guard<std::mutex> l(g_lock);
    g_finished.clear();
    load_cleared();
    auto hide = [](const std::string& path) {
        if (!path.empty() && lib::file_exists(path)) g_cleared.set(path, (int64_t)lib::file_size(path));
    };
    for (const auto& file : files) hide(file);
    for (const auto& j : g_jobs) {
        if (live_state(j.state)) continue;
        hide(j.path);
        hide(j.path + ".part");
    }
    lib::write_file_atomic(g_cleared_file, g_cleared.dump());
    g_jobs.erase(std::remove_if(g_jobs.begin(), g_jobs.end(), [](const Job& j) { return !live_state(j.state); }),
                 g_jobs.end());
    changed();
}

uint64_t Downloads::revision() const { return g_revision.load(); }

void Downloads::set_install_status(const std::string& path, DownloadInstallState state, const std::string& message) {
    std::lock_guard<std::mutex> lock(g_lock);
    for (auto& job : g_jobs) if (job.path == path && job.state == JobState::Done) {
        job.install_state = state;
        job.install_message = message;
        job.installed = state == DownloadInstallState::Installed;
    }
    lib::request_redraw();
}

bool Downloads::delete_files(const std::string& selected, std::string& problem) {
    std::string path = selected;
    for (const char* suffix : {".part.chunks", ".part.meta", ".part"}) {
        if (lib::ends_with(path, suffix)) { path.resize(path.size() - strlen(suffix)); break; }
    }
    const bool image = lib::ends_with(lib::lower(path), ".iso");
    if (!image && !lib::ends_with(lib::lower(path), ".pkg")) { problem = N_("This is not a downloaded PKG file."); return false; }
    std::lock_guard<std::mutex> lock(g_lock);
    for (const auto& job : g_jobs) if (job.path == path &&
        (active_state(job.state) || g_current_url == job.item.url)) {
        problem = N_("Stop this download and wait for it to finish stopping before deleting its files.");
        return false;
    }
    if (installation_uses_file(path)) { problem = N_("The installer is still using this PKG. Wait for installation to finish."); return false; }
    std::vector<std::string> files = image ? image_files(path) : lib::http_partial_files(path);
    if (!image) files.insert(files.begin(), path);
    for (const auto& file : files) {
        if (lib::file_exists(file) && !lib::remove_file(file)) {
            problem = Tf("Could not delete {1}.", {file});
            ++g_revision;
            return false;
        }
    }
    std::set<uint64_t> removed;
    for (const auto& job : g_jobs) if (job.path == path) removed.insert(job.id);
    g_jobs.erase(std::remove_if(g_jobs.begin(), g_jobs.end(), [&](const Job& job) { return job.path == path; }), g_jobs.end());
    g_finished.erase(std::remove_if(g_finished.begin(), g_finished.end(), [&](uint64_t id) { return removed.count(id) != 0; }), g_finished.end());
    show_file(path);
    changed();
    lib::request_redraw();
    problem.clear();
    return true;
}

bool Downloads::file_cleared(const std::string& path, uint64_t size) const {
    std::lock_guard<std::mutex> l(g_lock);
    load_cleared();
    return g_cleared.has(path) && g_cleared[path].integer(-1) == (int64_t)size;
}

bool Downloads::contains(const std::string& url) const {
    std::lock_guard<std::mutex> l(g_lock);
    return find(url) != nullptr;
}

std::vector<Job> Downloads::snapshot() const {
    std::lock_guard<std::mutex> l(g_lock);
    return g_jobs;
}

int Downloads::active() const {
    std::lock_guard<std::mutex> l(g_lock);
    int n = 0;
    for (const auto& j : g_jobs)
        if (j.state == JobState::Queued || j.state == JobState::Downloading) ++n;
    return n;
}

Downloads::FileState Downloads::file_state(const Item& item, const std::string& selected) {
    const std::string path = selected.empty() ? package_path(item) : selected;
    if (path.empty()) return FileState::None;
    if (item.disc_image()) {
        if (image_exists(path)) return FileState::Complete;
        return image_partial(path) ? FileState::Partial : FileState::None;
    }
    if (lib::file_exists(path)) {
        if (!is_package_file(path) || (item.size && item.size_exact && lib::file_size(path) != item.size))
            return FileState::Partial;
        return FileState::Complete;
    }
    if (lib::file_exists(path + ".part")) return FileState::Partial;
    return FileState::None;
}

namespace {

std::atomic<bool> g_drive_check_running{false};
uint64_t g_drive_checked_ms = 0;
constexpr uint64_t kDriveCheckMs = 3000;

struct Waiting {
    uint64_t id;
    std::string path;
    uint64_t done;
};

void resume_returned_drives(const std::vector<Waiting>& waiting) {
    std::vector<uint64_t> back;
    for (const Waiting& w : waiting)
        if (destination_available(w.path) && (!w.done || lib::http_partial_bytes(w.path) || lib::file_exists(w.path)))
            back.push_back(w.id);
    bool resumed = false;
    {
        std::lock_guard<std::mutex> l(g_lock);
        for (uint64_t id : back) {
            Job* j = by_id(id);
            if (!j || j->state != JobState::Paused || j->message != kDriveMissing) continue;
            j->state = JobState::Queued;
            j->message.clear();
            j->retries = 0;
            j->retry_at_ms = 0;
            resumed = true;
            LOG("downloads: %s: %s is back; it resumes", j->item.title_id.c_str(), destination_name(j->path).c_str());
        }
        if (resumed) changed();
    }
    g_drive_check_running = false;
    if (resumed) {
        g_wake.notify_all();
        lib::request_redraw();
    }
}

}

std::vector<std::string> Downloads::tick() {
    std::vector<std::string> messages;
    std::vector<Job> finished;
    const uint64_t now = pal::clock().now_ms();
    bool released = false, counting = false;
    std::vector<Waiting> drive_missing;
    {
        std::lock_guard<std::mutex> l(g_lock);
        while (!g_finished.empty()) {
            if (Job* j = by_id(g_finished.front())) finished.push_back(*j);
            g_finished.pop_front();
        }
        for (auto& j : g_jobs) {
            if (j.state == JobState::Queued && j.retry_at_ms) {
                if (j.retry_at_ms <= now) {
                    j.retry_at_ms = 0;
                    released = true;
                    LOG("downloads: %s: retry %d of %d", j.item.title_id.c_str(), j.retries, kMaxRetries);
                } else {
                    counting = true;
                }
            } else if (j.state == JobState::Paused && j.message == kDriveMissing) {
                drive_missing.push_back({j.id, j.path, j.done});
            }
        }
        if (released) changed();
    }
    if (released) g_wake.notify_all();
    static uint64_t redrawn_s = 0;
    if ((counting || released) && now / 1000 != redrawn_s) {
        redrawn_s = now / 1000;
        lib::request_redraw();
    }
    if (!drive_missing.empty() && now - g_drive_checked_ms >= kDriveCheckMs && !g_drive_check_running) {
        g_drive_checked_ms = now;
        g_drive_check_running = true;
        lib::run_async([drive_missing] { resume_returned_drives(drive_missing); }, 3);
    }
    for (const Job& job : finished)
        messages.push_back(job.item.name + ": " +
                           (job.item.disc_image() ? T("Ready to play") + (job.message.empty() ? "" : ". " + T(job.message))
                                                  : T(job.message)));
    return messages;
}

}
