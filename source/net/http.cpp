#include "net/http.h"

#include <stdio.h>
#include <stdint.h>
#include <time.h>
#include <unistd.h>

#include <atomic>
#include <chrono>
#include <map>
#include <mutex>
#include <thread>
#include <vector>

#include "core/fs.h"
#include "core/json.h"
#include "core/log.h"
#include "core/text.h"
#include "core/worker.h"
#include "net/client.h"
#include "net/retry.h"
#include "net/url.h"
#include "pal/services.h"
#include "core/i18n.h"

namespace lib {

namespace {

std::map<std::string, LocalRequestHandler> g_local;

std::string origin_of(const std::string& url) {
    Url u;
    return parse_url(url, u) ? lower(u.origin()) : std::string();
}

std::string log_target(const std::string& url) {
    Url u;
    if (!parse_url(url, u)) return "(invalid)";
    return u.origin() + url_path_only(u.path).substr(0, 120);
}

thread_local bool t_skip_verification = false;
thread_local const std::function<bool()>* t_stop = nullptr;

std::string header_safe(const std::string& value) {
    if (value.size() > 512) return "";
    for (unsigned char c : value)
        if (c < 0x20 || c == 0x7F) return "";
    return value;
}

HttpResponse perform(const HttpRequest& request, const BodySink& sink, uint64_t* total_out,
                     const HeadHook& head = nullptr) {
    HttpResponse response;
    std::string url = request.url;
    std::string method = request.method;
    std::string body = request.body;
    for (int hop = 0; hop <= request.max_redirects; ++hop) {
        Url parsed;
        if (!parse_url(url, parsed)) {
            response.error = N_("The address is not a valid http:// or https:// URL.");
            return response;
        }
        RequestHeaders headers;
        if (!request.scoped_headers.empty())
            headers = headers_for_hop(request.scoped_headers, request.scope_url.empty() ? request.url : request.scope_url,
                                      url);
        headers.insert(headers.end(), request.headers.begin(), request.headers.end());
        bool has_agent = false;
        for (const auto& header : headers) if (iequals(header.first, "User-Agent")) has_agent = true;
        if (!has_agent) headers.emplace_back("User-Agent", user_agent());
        headers.emplace_back("Accept-Encoding", "identity");

        HttpRawResult raw;
        uint64_t started_ms = 0;
        auto local = g_local.find(origin_of(url));
        if (local != g_local.end()) {
            std::string data;
            local->second(url, headers, raw, data);
            raw.content_length = data.size();
            const bool redirect = raw.status >= 300 && raw.status < 400 && !raw.location.empty();
            if (!redirect && method != "HEAD" && (!head || head(raw)) && !data.empty()) sink(data.data(), data.size());
        } else {
            LOGD("HTTP %s %s", method.c_str(), log_target(url).c_str());
            started_ms = pal::clock().now_ms();
            if (request.stop && request.stop()) {
                raw.error = kHttpStopped;
            } else {
                t_skip_verification = !request.verify_certificate;
                t_stop = request.stop ? &request.stop : nullptr;
                raw = http_perform(method, url, body, headers, request.timeout_seconds, sink, head);
                t_skip_verification = false;
                t_stop = nullptr;
                if (raw.status < 0 && request.stop && request.stop()) raw.error = kHttpStopped;
            }
        }
        response.status = raw.status;
        response.content_type = raw.content_type;
        response.content_range = raw.content_range;
        response.error = raw.error;
        response.final_url = url;
        if (total_out) *total_out = raw.content_length;
        response.content_length = raw.content_length;
        response.etag = header_safe(raw.etag);
        response.last_modified = header_safe(raw.last_modified);
        response.retry_after = raw.retry_after;
        if (local == g_local.end()) {
            const unsigned long took = (unsigned long)(pal::clock().now_ms() - started_ms);
            if (raw.error == kHttpStopped)
                LOG("HTTP %s %s: stopped (%lu ms)", method.c_str(), log_target(url).c_str(), took);
            else if (raw.status < 0 || raw.status >= 400)
                LOG("HTTP %s %s: status %d %s (%lu ms)", method.c_str(), log_target(url).c_str(), raw.status,
                    raw.error.c_str(), took);
            else
                LOGD("HTTP %s %s: status %d %s (%lu ms, %lu bytes)", method.c_str(), log_target(url).c_str(),
                     raw.status, raw.error.c_str(), took, (unsigned long)raw.content_length);
        }
        if (request.follow_redirects &&
            (raw.status == 301 || raw.status == 302 || raw.status == 303 || raw.status == 307 || raw.status == 308) &&
            !raw.location.empty()) {
            url = resolve_url(url, raw.location);
            if (raw.status == 303 || ((raw.status == 301 || raw.status == 302) && method == "POST")) {
                method = "GET";
                body.clear();
            }
            continue;
        }
        return response;
    }
    response.error = N_("Too many redirects.");
    response.status = -1;
    return response;
}

std::vector<const ScopedHeader*> choose_headers(const std::vector<ScopedHeader>& headers, const Url& url) {
    std::vector<const ScopedHeader*> out;
    const std::string host = lower(url.host);
    const std::string host_port = host + ":" + std::to_string(url.port);
    const auto apply = [&](const ScopedHeader& h) {
        for (auto& existing : out)
            if (iequals(existing->name, h.name)) {
                existing = &h;
                return;
            }
        out.push_back(&h);
    };
    for (const auto& h : headers)
        if (h.host.empty()) apply(h);
    for (const auto& h : headers)
        if (!h.host.empty() && (h.host == host || h.host == host_port)) apply(h);
    return out;
}

}

bool credential_header(const std::string& name) {
    const std::string n = lower(name);
    if (n == "cookie" || n == "authorization" || n == "proxy-authorization") return true;
    for (const char* part : {"auth", "token", "key", "secret", "session", "cookie", "pass"})
        if (n.find(part) != std::string::npos) return true;
    return false;
}

RequestHeaders headers_for_url(const std::vector<ScopedHeader>& headers, const std::string& url) {
    RequestHeaders out;
    Url parsed;
    if (headers.empty() || !parse_url(url, parsed)) return out;
    for (const ScopedHeader* h : choose_headers(headers, parsed)) out.emplace_back(h->name, h->value);
    return out;
}

RequestHeaders headers_for_hop(const std::vector<ScopedHeader>& headers, const std::string& first_url,
                               const std::string& url) {
    RequestHeaders out;
    Url first, parsed;
    if (headers.empty() || !parse_url(url, parsed)) return out;
    if (!parse_url(first_url, first)) first = parsed;
    const bool other_host = lower(first.host) != lower(parsed.host);
    const bool downgraded = lower(first.scheme) == "https" && lower(parsed.scheme) != "https";
    std::vector<ScopedHeader> kept;
    for (const auto& h : headers) {
        const bool bound = !h.host.empty();
        if (downgraded && (bound || credential_header(h.name))) continue;
        if (!bound && other_host && credential_header(h.name)) continue;
        kept.push_back(h);
    }
    for (const ScopedHeader* h : choose_headers(kept, parsed)) out.emplace_back(h->name, h->value);
    return out;
}

void http_register_local_request(const std::string& origin, LocalRequestHandler handler) {
    g_local[origin_of(origin)] = std::move(handler);
}


namespace {

std::atomic<bool> g_aborting{false};
std::atomic<uint64_t> g_jitter_state{0};

}

uint64_t jitter_random() {
    uint64_t expected = 0;
    g_jitter_state.compare_exchange_strong(expected,
                                           (((uint64_t)time(nullptr) << 20) ^ (uint64_t)(uintptr_t)&expected) | 1);
    uint64_t z = (g_jitter_state += 0x9E3779B97F4A7C15ull);
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
    return z ^ (z >> 31);
}

namespace {

void backoff_sleep(int64_t ms) {
    for (int64_t left = ms; left > 0 && !g_aborting; left -= 50)
        usleep((useconds_t)std::min<int64_t>(50, left) * 1000);
}

HttpResponse request_once(const HttpRequest& request) {
    std::string body;
    bool too_big = false;
    HttpResponse response = perform(request, [&](const char* data, size_t size) {
        if (body.size() + size > request.max_bytes) {
            too_big = true;
            return false;
        }
        body.append(data, size);
        return true;
    }, nullptr);
    if (too_big) {
        response.status = -1;
        response.error = "The response is larger than " + format_bytes(request.max_bytes) + ".";
        return response;
    }
    response.body = std::move(body);
    return response;
}

}

void http_abort_all() {
    g_aborting = true;
    http_transport_abort_all();
}

bool http_aborting() { return g_aborting; }

HttpResponse http_request(const HttpRequest& request) {
    Url parsed;
    const bool repeatable = parse_url(request.url, parsed);
    for (int attempt = 1;; ++attempt) {
        HttpResponse response = request_once(request);
        response.attempts = attempt;
        if (!repeatable || g_aborting || (request.stop && request.stop())) return response;
        if (response.status == -1 && starts_with(response.error, "The response is larger than")) return response;
        const int64_t wait = retry_wait_ms(request.retry, request.method, response, attempt + 1,
                                           (int64_t)time(nullptr), jitter_random());
        if (wait < 0) return response;
        LOG("HTTP %s %s: attempt %d of %d failed (status %d%s%s); again in %lld ms", request.method.c_str(),
            log_target(request.url).c_str(), attempt, request.retry.attempts, response.status,
            response.retry_after.empty() ? "" : ", Retry-After ", response.retry_after.c_str(), (long long)wait);
        backoff_sleep(wait);
        if (g_aborting || (request.stop && request.stop())) return response;
    }
}

namespace {

bool has_header(const HttpRequest& request, const char* name) {
    for (const auto& header : request.headers)
        if (iequals(header.first, name)) return true;
    return false;
}

std::string clean_validator(const std::string& value) {
    if (value.empty() || value.size() > 512) return "";
    for (unsigned char c : value)
        if (c < 0x20 || c == 0x7F) return "";
    return value;
}

RemoteValidators validators_of(const HttpRawResult& raw) {
    return {clean_validator(raw.etag), clean_validator(raw.last_modified)};
}

std::string strong_part(const std::string& etag) { return starts_with(etag, "W/") ? etag.substr(2) : etag; }

bool hash_and_time_etag(const std::string& etag) {
    const std::string e = strong_part(etag);
    const size_t colon = e.find(':');
    if (e.size() < 4 || e.front() != '"' || e.back() != '"' || colon == std::string::npos || colon < 9) return false;
    for (size_t i = 1; i < colon; ++i)
        if (!isxdigit((unsigned char)e[i])) return false;
    for (size_t i = colon + 1; i + 1 < e.size(); ++i)
        if (!isdigit((unsigned char)e[i]) && e[i] != '.') return false;
    return true;
}
std::string etag_identity(const std::string& etag) {
    const std::string e = strong_part(etag);
    return hash_and_time_etag(etag) ? e.substr(0, e.find(':')) : e;
}

struct PartialNotes {
    bool known = false;
    RemoteValidators validators;
    uint64_t total = 0;
};

PartialNotes read_notes(const std::string& notes_path) {
    PartialNotes notes;
    std::string text;
    bool ok = false;
    if (!read_file(notes_path, text, 64 * 1024)) return notes;
    const Json saved = Json::parse(text, &ok);
    if (!ok || !saved.is_object() || saved["version"].integer() != 1) return notes;
    const int64_t total = saved["total"].integer();
    if (total < 0) return notes;
    notes.known = true;
    notes.total = (uint64_t)total;
    notes.validators = {clean_validator(saved["etag"].str()), clean_validator(saved["last_modified"].str())};
    return notes;
}

bool write_notes(const std::string& notes_path, const RemoteValidators& validators, uint64_t total) {
    Json root = Json::object();
    root.set("version", 1);
    root.set("total", (int64_t)total);
    root.set("etag", validators.etag);
    root.set("last_modified", validators.last_modified);
    return write_file_atomic(notes_path, root.dump());
}

}

std::string RemoteValidators::if_range() const {
    if (!etag.empty() && hash_and_time_etag(etag) && !last_modified.empty()) return last_modified;
    if (!etag.empty() && !starts_with(etag, "W/")) return etag;
    return last_modified;
}

RemoteMatch compare_validators(const RemoteValidators& saved, const RemoteValidators& current) {
    if (!saved.etag.empty() && !current.etag.empty())
        return etag_identity(saved.etag) == etag_identity(current.etag) ? RemoteMatch::Same : RemoteMatch::Changed;
    if (!saved.last_modified.empty() && !current.last_modified.empty())
        return saved.last_modified == current.last_modified ? RemoteMatch::Same : RemoteMatch::Changed;
    return RemoteMatch::Unverifiable;
}

std::vector<std::string> http_partial_files(const std::string& path) {
    std::vector<std::string> files{path + ".part", path + ".part.chunks", path + ".part.sparse", path + ".part.meta"};
    for (size_t i = 0; i < 64 && file_exists(path + "." + std::to_string(i) + ".part"); ++i)
        files.push_back(path + "." + std::to_string(i) + ".part");
    return files;
}

HttpResponse http_download(const HttpRequest& request, const std::string& path, const Progress& progress,
                           bool resume, const SpaceCheck& space) {
    const std::string temp = path + ".part", notes_path = temp + ".meta";
    const bool track = resume && !has_header(request, "Range");
    bool remote_changed = false;
    HttpResponse response;
    for (int attempt = 0; attempt < 2; ++attempt) {
        const uint64_t have = resume && file_exists(temp) ? file_size(temp) : 0;
        PartialNotes saved;
        if (track) {
            if (have > 0) saved = read_notes(notes_path);
            else if (file_exists(notes_path)) remove_file(notes_path);
        }
        if (track && have > 0 && saved.known && saved.total == have) {
            LOG("download: the partial file is already complete; saving it");
            if (rename_file(temp, path)) {
                remove_file(notes_path);
                response = HttpResponse();
                response.status = 200;
                response.content_length = have;
                if (progress) progress(have, have);
            } else {
                response.status = -1;
                response.error = "Could not save " + path + ".";
                response.storage_failed = true;
            }
            break;
        }
        HttpRequest req = request;
        const std::string condition = have > 0 && saved.known ? saved.validators.if_range() : std::string();
        if (have > 0) {
            LOG("download: continuing from %llu of %llu bytes%s", (unsigned long long)have,
                (unsigned long long)saved.total, condition.empty() ? "" : " (If-Range)");
            req.headers.emplace_back("Range", "bytes=" + std::to_string(have) + "-");
            if (!condition.empty()) req.headers.emplace_back("If-Range", condition);
        }
        FILE* out = nullptr;
        uint64_t done = 0, total = 0;
        bool write_failed = false, cancelled = false, open_failed = false, bad_range = false;
        bool changed = false, no_space = false;
        uint64_t unsatisfiable_total = 0;
        std::string space_error;
        auto head = [&](const HttpRawResult& raw) {
            if (raw.status == 416) {
                unsigned long long full = 0;
                if (sscanf(raw.content_range.c_str(), "bytes */%llu", &full) == 1) unsatisfiable_total = full;
            }
            if (raw.status < 200 || raw.status >= 300) return true;
            const RemoteValidators current = validators_of(raw);
            if (raw.status == 206 && have > 0) {
                unsigned long long start = 0, end = 0, full = 0;
                if (sscanf(raw.content_range.c_str(), "bytes %llu-%llu/%llu", &start, &end, &full) != 3 ||
                    start != have || end < start || end >= full || end + 1 != full ||
                    (raw.content_length && raw.content_length != end - start + 1)) {
                    bad_range = true;
                    return false;
                }
                if (track && saved.known &&
                    ((saved.total && saved.total != full) ||
                     compare_validators(saved.validators, current) == RemoteMatch::Changed)) {
                    changed = true;
                    return false;
                }
                if (space && !space(full - have, full, space_error)) {
                    no_space = true;
                    return false;
                }
                if (track && (!saved.known || (!saved.validators.any() && current.any()))) {
                    LOG("download: %s; continuing on its size alone",
                        saved.known ? "the partial file's notes hold no validators"
                                    : "the partial file predates remote-file validation");
                    write_notes(notes_path, current, full);
                } else if (track && !current.any()) {
                    LOGD("download: the server gives no ETag or Last-Modified; continuing on its size alone");
                }
                out = open_file(temp, "ab");
                done = have;
                total = full;
            } else {
                const uint64_t length = raw.content_length;
                if (space && !space(length > have ? length - have : 0, length, space_error)) {
                    no_space = true;
                    return false;
                }
                if (have > 0) {
                    const RemoteMatch match = saved.known ? compare_validators(saved.validators, current)
                                                          : RemoteMatch::Unverifiable;
                    if (match == RemoteMatch::Changed || (match == RemoteMatch::Unverifiable && !condition.empty()) ||
                        (saved.known && saved.total && length && saved.total != length))
                        remote_changed = true;
                    LOG("download: %s; starting again from the beginning",
                        remote_changed ? "the file changed on the server" : "the server sent the whole file");
                }
                if (track) {
                    if (saved.known) remove_file(notes_path);
                    if (have > 0) remove_file(temp);
                    write_notes(notes_path, current, length);
                }
                out = open_file(temp, "wb");
                done = 0;
                total = length;
            }
            if (!out) open_failed = true;
            else setvbuf(out, nullptr, _IOFBF, 1 << 20);
            return out != nullptr;
        };
        response = perform(req, [&](const char* data, size_t size) {
            if (!out) return true;
            if (fwrite(data, 1, size, out) != size) {
                write_failed = true;
                return false;
            }
            done += size;
            if (progress && !progress(done, total)) {
                cancelled = true;
                return false;
            }
            return true;
        }, nullptr, head);
        const bool closed = !out || fclose(out) == 0;
        if (response.status == 416 && have > 0 && unsatisfiable_total == have) {
            LOG("download: the server says the partial file is complete; saving it");
            response.status = 200;
            response.error.clear();
            done = total = have;
        }
        if (changed && attempt == 0) {
            LOG("download: the file changed on the server; the partial file was discarded and it starts again");
            remove_file(notes_path);
            remove_file(temp);
            remote_changed = true;
            continue;
        }
        if (bad_range) {
            response.status = -1;
            response.error = N_("The server sent an invalid resume range. The partial file was kept.");
        } else if (changed) {
            response.status = -1;
            response.error = N_("The file on the server keeps changing. Try again later.");
        } else if (no_space) {
            response.status = -1;
            response.error = space_error.empty() ? N_("Not enough free space for this download.") : space_error;
            response.insufficient_space = true;
        } else if (open_failed) {
            response.status = -1;
            response.error = "Could not create " + path + ".";
            response.storage_failed = true;
        } else if (write_failed || !closed) {
            response.status = -1;
            response.error = N_("Could not write the file (is the storage full?).");
            response.storage_failed = true;
        } else if (cancelled) {
            response.status = -1;
            response.error = "Cancelled.";
        } else if (response.ok() && total && done != total) {
            response.status = -1;
            response.error = N_("The download ended early.");
        }
        if (response.ok()) {
            if (!rename_file(temp, path)) {
                response.status = -1;
                response.error = "Could not save " + path + ".";
                response.storage_failed = true;
            } else if (track) {
                remove_file(notes_path);
            }
        }
        if (!response.ok() && !no_space && (!resume || open_failed)) remove_file(temp);
        if (open_failed && track) remove_file(notes_path);
        break;
    }
    response.remote_changed = remote_changed;
    return response;
}

namespace {
uint64_t g_parallel_chunk = 64ull * 1024 * 1024;
constexpr size_t kMaxSplitParts = 64;

std::string split_data_part(const std::string& path, size_t index) {
    return path + "." + std::to_string(index) + ".part";
}

bool partial_data_exists(const std::string& path) {
    return file_exists(path + ".part") || file_exists(split_data_part(path, 0));
}

void remove_partial_data(const std::string& path) {
    remove_file(path + ".part");
    for (size_t i = 0; i < kMaxSplitParts && file_exists(split_data_part(path, i)); ++i) remove_file(split_data_part(path, i));
}

uint64_t partial_data_size(const std::string& path, uint64_t split) {
    if (!split) return file_size(path + ".part");
    uint64_t size = 0;
    for (size_t i = 0; i < kMaxSplitParts && file_exists(split_data_part(path, i)); ++i)
        if (const uint64_t bytes = file_size(split_data_part(path, i))) size = (uint64_t)i * split + bytes;
    return size;
}

class ChunkWriter {
public:
    ChunkWriter(const std::string& path, uint64_t split) : path_(path), split_(split) {}
    ~ChunkWriter() { close(); }
    bool open() { return split_ ? true : (file_ = fopen((path_ + ".part").c_str(), "r+b")) != nullptr && buffered(); }
    bool seek(uint64_t at) {
        at_ = at;
        if (!split_) return seek_file(file_, at);
        return select(at);
    }
    bool write(const char* data, size_t size) {
        while (size > 0) {
            size_t n = size;
            if (split_) {
                if (!select(at_)) return false;
                n = (size_t)std::min<uint64_t>(size, split_ - at_ % split_);
            }
            if (fwrite(data, 1, n, file_) != n) return false;
            at_ += n;
            data += n;
            size -= n;
        }
        return true;
    }
    bool flush() { return !file_ || fflush(file_) == 0; }
    uint64_t position() const { return at_; }
    void close() {
        if (file_) fclose(file_);
        file_ = nullptr;
    }

private:
    bool buffered() {
        setvbuf(file_, nullptr, _IOFBF, 1 << 20);
        return true;
    }
    bool select(uint64_t at) {
        const size_t index = (size_t)(at / split_);
        if (file_ && index == index_) return seek_file(file_, at % split_);
        close();
        file_ = fopen(split_data_part(path_, index).c_str(), "r+b");
        index_ = index;
        return file_ && buffered() && seek_file(file_, at % split_);
    }
    std::string path_;
    uint64_t split_ = 0;
    FILE* file_ = nullptr;
    size_t index_ = 0;
    uint64_t at_ = 0;
};

bool read_chunk_notes(const Json& saved, uint64_t disk_size, std::vector<uint64_t>& done) {
    const int64_t total = saved["total"].integer(), chunk = saved["chunk"].integer();
    if (!saved.is_object() || total <= 0 || chunk <= 0) return false;
    const uint64_t count = ((uint64_t)total + (uint64_t)chunk - 1) / (uint64_t)chunk;
    if (count > (1u << 20) || saved["done"].size() != count) return false;
    done.assign((size_t)count, 0);
    for (size_t i = 0; i < done.size(); ++i) {
        const uint64_t offset = (uint64_t)i * (uint64_t)chunk;
        const uint64_t size = std::min<uint64_t>((uint64_t)chunk, (uint64_t)total - offset);
        const uint64_t available = disk_size > offset ? disk_size - offset : 0;
        const int64_t recorded = saved["done"][i].integer();
        done[i] = std::min<uint64_t>(recorded > 0 ? (uint64_t)recorded : 0, std::min(size, available));
    }
    return true;
}

constexpr int kMaxConnections = 8;
std::mutex g_team_lock;
lib::ThreadTeam* g_connection_team = nullptr;
lib::ThreadTeam& connection_team() {
    std::lock_guard<std::mutex> l(g_team_lock);
    if (!g_connection_team) g_connection_team = new lib::ThreadTeam(kMaxConnections);
    return *g_connection_team;
}

HttpResponse parallel_once(const HttpRequest& request, const std::string& path, const Progress& progress,
                           int connections, bool sequential_only, const SpaceCheck& space, uint64_t split_bytes,
                           bool& remote_changed, bool& changed_midway) {
    const std::string temp = path + ".part", state_path = temp + ".chunks", notes_path = temp + ".meta";
    const std::string sparse_path = temp + ".sparse";
    bool have_state = file_exists(state_path);
    if (!have_state && file_exists(sparse_path)) {
        std::string text;
        bool ok = false;
        if (read_file(state_path + ".tmp", text, 4 << 20) && Json::parse(text, &ok).is_object() && ok &&
            rename_file(state_path + ".tmp", state_path)) {
            LOG("download: the resume notes were restored from their last copy");
            have_state = true;
        } else {
            LOG("download: the resume notes of a partial file written by ranges are missing; it starts again");
            remove_partial_data(path);
            remove_file(notes_path);
            remove_file(sparse_path);
        }
    }
    if (have_state && !partial_data_exists(path)) {
        remove_file(state_path);
        remove_file(sparse_path);
        have_state = false;
    }
    const auto sequential = [&] {
        if (have_state || file_exists(sparse_path)) {
            remove_file(state_path);
            remove_partial_data(path);
            remove_file(notes_path);
            remove_file(sparse_path);
        }
        return http_download(request, path, progress, true, space);
    };
    if (sequential_only || (connections <= 1 && !have_state)) return sequential();
    connections = std::max(1, std::min(connections, 8));

    uint64_t total = 0;
    std::string direct_url;
    RemoteValidators validators;
    {
        HttpRequest probe = request;
        probe.headers.emplace_back("Range", "bytes=0-0");
        probe.timeout_seconds = 20;
        std::string range;
        const HttpResponse r = perform(probe, [](const char*, size_t) { return true; }, nullptr,
                                       [&](const HttpRawResult& raw) {
                                           range = raw.content_range;
                                           validators = validators_of(raw);
                                           return false;
                                       });
        unsigned long long a = 0, b = 0, full = 0;
        if (r.status != 206 || sscanf(range.c_str(), "bytes %llu-%llu/%llu", &a, &b, &full) != 3 || full == 0) {
            if (r.status < 0 || r.status >= 400) {
                HttpResponse failed = r;
                if (failed.error.empty() && failed.status < 0) failed.error = N_("No response from the server.");
                return failed;
            }
            if (split_bytes && (!r.content_length || r.content_length > split_bytes)) {
                HttpResponse refused;
                refused.error = N_("The server cannot send this file in parts, which a FAT32 drive needs for files of "
                                   "4 GB or more. Download it to the console, or to an exFAT or NTFS drive.");
                refused.insufficient_space = true;
                return refused;
            }
            return sequential();
        }
        total = full;
        direct_url = r.final_url;
    }
    const uint64_t chunk = g_parallel_chunk;
    const uint64_t split = split_bytes && total > split_bytes ? split_bytes : 0;
    if (total < 2 * chunk && !have_state && !split) return sequential();
    if (split && file_exists(temp)) remove_file(temp);

    const size_t count = (size_t)((total + chunk - 1) / chunk);
    std::vector<uint64_t> done(count, 0);
    const auto size_of = [&](size_t i) { return std::min<uint64_t>(chunk, total - (uint64_t)i * chunk); };
    bool fresh = true;
    if (have_state) {
        std::string text;
        bool ok = false;
        const Json saved = read_file(state_path, text, 4 << 20) ? Json::parse(text, &ok) : Json();
        const bool readable = ok && saved.is_object();
        const bool same_size = readable && (uint64_t)saved["total"].integer() == total &&
                               (uint64_t)saved["split"].integer(0) == split;
        const RemoteValidators noted{clean_validator(saved["etag"].str()), clean_validator(saved["last_modified"].str())};
        const RemoteMatch match = compare_validators(noted, validators);
        std::vector<uint64_t> restored;
        if (same_size && (uint64_t)saved["chunk"].integer() == chunk && match != RemoteMatch::Changed &&
            read_chunk_notes(saved, partial_data_size(path, split), restored) && restored.size() == count) {
            done = restored;
            fresh = false;
            if (match == RemoteMatch::Unverifiable)
                LOG("download: the server gives no ETag or Last-Modified; continuing on the size alone");
        } else {
            if (readable && (!same_size || match == RemoteMatch::Changed)) {
                remote_changed = true;
                LOG("download: the file changed on the server; the partial file was discarded and it starts again");
            }
            remove_file(state_path);
            remove_partial_data(path);
            remove_file(sparse_path);
        }
    } else if (file_exists(temp)) {
        const PartialNotes notes = read_notes(notes_path);
        if (notes.known && ((notes.total && notes.total != total) ||
                            compare_validators(notes.validators, validators) == RemoteMatch::Changed)) {
            remote_changed = true;
            LOG("download: the file changed on the server; the partial file was discarded and it starts again");
            remove_file(temp);
        } else {
            if (!notes.known) LOG("download: the partial file predates remote-file validation; continuing on its size alone");
            uint64_t have = std::min<uint64_t>(file_size(temp), total);
            for (size_t i = 0; i < count && have > 0; ++i) {
                done[i] = std::min<uint64_t>(have, size_of(i));
                have -= done[i];
            }
            fresh = false;
        }
    }
    if (fresh || !partial_data_exists(path)) std::fill(done.begin(), done.end(), 0);
    if (space) {
        uint64_t saved_bytes = 0;
        for (size_t i = 0; i < count; ++i) saved_bytes += done[i];
        std::string error;
        if (!space(total - std::min(total, saved_bytes), total, error)) {
            HttpResponse r;
            r.error = error.empty() ? N_("Not enough free space for this download.") : error;
            r.insufficient_space = true;
            return r;
        }
    }
    if (fresh || !partial_data_exists(path)) {
        const size_t files = split ? (size_t)((total + split - 1) / split) : 1;
        for (size_t i = 0; i < files; ++i) {
            FILE* created = fopen((split ? split_data_part(path, i) : temp).c_str(), "wb");
            if (!created) {
                remove_partial_data(path);
                HttpResponse r;
                r.error = "Could not create " + path + ".";
                r.storage_failed = true;
                return r;
            }
            fclose(created);
        }
    }

    std::mutex lock;
    std::vector<char> taken(count, 0);
    std::atomic<bool> stop{false}, changed{false};
    std::atomic<uint64_t> received{0};
    for (size_t i = 0; i < count; ++i) received += done[i];
    HttpResponse failure;
    bool failed = false, write_failed = false;
    const std::string condition = validators.if_range();

    const auto save_state = [&](uint64_t margin) {
        Json list = Json::array();
        {
            std::lock_guard<std::mutex> l(lock);
            for (size_t i = 0; i < count; ++i)
                list.push((int64_t)(done[i] >= size_of(i) && !taken[i] ? done[i] : done[i] > margin ? done[i] - margin : 0));
        }
        Json root = Json::object();
        root.set("version", 2);
        root.set("total", (int64_t)total);
        root.set("chunk", (int64_t)chunk);
        if (split) root.set("split", (int64_t)split);
        root.set("etag", validators.etag);
        root.set("last_modified", validators.last_modified);
        root.set("done", list);
        write_file_atomic(state_path, root.dump());
    };
    save_state(0);
    if (!file_exists(sparse_path)) write_file_atomic(sparse_path, "written by ranges; see .chunks\n");
    if (file_exists(notes_path)) remove_file(notes_path);

    auto worker = [&] {
        ChunkWriter out(path, split);
        if (!out.open()) {
            std::lock_guard<std::mutex> l(lock);
            write_failed = true;
            stop = true;
            return;
        }
        bool use_direct = !direct_url.empty();
        int failures = 0;
        while (!stop) {
            size_t i = count;
            uint64_t from = 0;
            {
                std::lock_guard<std::mutex> l(lock);
                for (size_t k = 0; k < count; ++k)
                    if (!taken[k] && done[k] < size_of(k)) { i = k; break; }
                if (i == count) break;
                taken[i] = 1;
                from = done[i];
            }
            const uint64_t start = (uint64_t)i * chunk + from, end = (uint64_t)i * chunk + size_of(i) - 1;
            HttpRequest r = request;
            r.stop = [&stop, &request] { return stop.load() || (request.stop && request.stop()); };
            if (use_direct) {
                r.url = direct_url;
                if (r.scope_url.empty()) r.scope_url = request.url;
            }
            r.headers.emplace_back("Range", "bytes=" + std::to_string(start) + "-" + std::to_string(end));
            if (!condition.empty()) r.headers.emplace_back("If-Range", condition);
            bool accepted = false, disk = true;
            const uint64_t before = from;
            const HttpResponse got = perform(r, [&](const char* data, size_t size) {
                if (!accepted) return true;
                const uint64_t write_start = pal::clock().now_ms();
                if (!out.write(data, size)) { disk = false; return false; }
                if (const uint64_t took = pal::clock().now_ms() - write_start; took >= 100)
                    LOG("download: writing %u bytes at %llu MB took %llu ms", (unsigned)size,
                        (unsigned long long)(out.position() >> 20), (unsigned long long)took);
                {
                    std::lock_guard<std::mutex> l(lock);
                    done[i] += size;
                }
                received += size;
                return !stop.load();
            }, nullptr, [&](const HttpRawResult& raw) {
                unsigned long long a = 0, b = 0, full = 0;
                const bool ranged = raw.status == 206 &&
                                    sscanf(raw.content_range.c_str(), "bytes %llu-%llu/%llu", &a, &b, &full) == 3;
                if ((raw.status == 200 && !condition.empty()) ||
                    (ranged && (full != total ||
                                compare_validators(validators, validators_of(raw)) == RemoteMatch::Changed))) {
                    changed = true;
                    stop = true;
                    return false;
                }
                accepted = ranged && a == start && b == end && out.seek(start);
                return accepted || raw.status >= 400;
            });
            const bool flushed = out.flush();
            std::unique_lock<std::mutex> l(lock);
            taken[i] = 0;
            if (!disk || !flushed) {
                write_failed = true;
                stop = true;
                break;
            }
            if (done[i] >= size_of(i)) { failures = 0; continue; }
            if (stop) break;
            if (done[i] > before) failures = 0;
            if (use_direct && !accepted) use_direct = false;
            if (++failures > 5) {
                if (!failed) {
                    failed = true;
                    failure = got;
                    if (failure.ok() || (failure.status == 206 && failure.error.empty())) {
                        failure.status = -1;
                        failure.error = N_("The download ended early.");
                    }
                }
                stop = true;
                break;
            }
            l.unlock();
            std::this_thread::sleep_for(std::chrono::milliseconds(400 * failures));
        }
        out.close();
    };
    std::atomic<int> next_connection{0};
    const std::function<void()> connection = [&] {
        if (next_connection++ >= connections) return;
        pal::threads().set_background_priority();
        worker();
    };
    const int team_threads = connection_team().start(connection);
    if (team_threads == 0) {
        HttpResponse response;
        response.error = N_("Could not start a download worker. The partial download was kept; try again.");
        return response;
    }
    LOG("download: %s with %d connections, %llu of %llu bytes saved", fresh ? "starting" : "resuming",
        std::min(connections, team_threads), (unsigned long long)received.load(), (unsigned long long)total);

    bool cancelled = false;
    int ticks = 0;
    for (;;) {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        if (progress && !stop && !progress(received.load(), total)) {
            cancelled = true;
            stop = true;
        }
        bool complete = true;
        {
            std::lock_guard<std::mutex> l(lock);
            for (size_t i = 0; i < count && complete; ++i) complete = done[i] >= size_of(i);
        }
        if (complete || stop) break;
        if (++ticks % 50 == 0) save_state(2 << 20);
    }
    stop = true;
    connection_team().wait();

    HttpResponse response;
    response.final_url = direct_url;
    response.content_length = total;
    if (changed) {
        LOG("download: the file changed on the server during the download; the partial file was discarded");
        remove_file(state_path);
        remove_partial_data(path);
        changed_midway = true;
        response.error = N_("The file changed on the server during the download.");
        return response;
    }
    bool complete = true;
    for (size_t i = 0; i < count && complete; ++i) complete = done[i] >= size_of(i);
    if (complete && !write_failed) {
        remove_file(sparse_path);
        remove_file(state_path);
        bool renamed = true;
        if (split) {
            for (size_t i = 0; renamed && i * split < total; ++i)
                renamed = rename_file(split_data_part(path, i), http_split_part(path, i));
        } else {
            renamed = rename_file(temp, path);
        }
        if (renamed) {
            response.status = 200;
            if (progress) progress(total, total);
        } else {
            response.error = "Could not save " + path + ".";
            response.storage_failed = true;
        }
        return response;
    }
    save_state(0);
    if (write_failed) {
        response.error = N_("Could not write the file (is the storage full?).");
        response.storage_failed = true;
    } else if (cancelled) response.error = "Cancelled.";
    else if (failed) response = failure;
    else response.error = N_("The download ended early.");
    if (response.status >= 200 && response.status < 300) response.status = -1;
    return response;
}
}

void http_set_parallel_chunk(uint64_t bytes) { g_parallel_chunk = bytes ? bytes : 64ull * 1024 * 1024; }

std::string http_split_part(const std::string& path, size_t index) { return path + "." + std::to_string(index); }

HttpResponse http_download_parallel(const HttpRequest& request, const std::string& path, const Progress& progress,
                                    int connections, bool sequential_only, const SpaceCheck& space,
                                    uint64_t split_bytes) {
    bool remote_changed = false, changed_midway = false;
    HttpResponse response = parallel_once(request, path, progress, connections, sequential_only, space, split_bytes,
                                          remote_changed, changed_midway);
    if (changed_midway) {
        remote_changed = true;
        changed_midway = false;
        response = parallel_once(request, path, progress, connections, sequential_only, space, split_bytes,
                                 remote_changed, changed_midway);
        if (changed_midway) {
            response = HttpResponse();
            response.error = N_("The file on the server keeps changing. Try again later.");
        }
    }
    response.remote_changed = response.remote_changed || remote_changed;
    return response;
}

uint64_t http_partial_bytes(const std::string& path) {
    const std::string temp = path + ".part", state_path = temp + ".chunks";
    if (partial_data_exists(path)) {
        const uint64_t disk_size = file_size(temp);
        std::string text;
        bool ok = false;
        std::vector<uint64_t> done;
        if (file_exists(state_path) && read_file(state_path, text, 4 << 20)) {
            const Json saved = Json::parse(text, &ok);
            const int64_t split = saved["split"].integer(0);
            if (ok && read_chunk_notes(saved, split > 0 ? partial_data_size(path, (uint64_t)split) : disk_size, done)) {
                uint64_t sum = 0;
                for (uint64_t bytes : done) sum += bytes;
                return sum;
            }
            return 0;
        }
        return disk_size;
    }
    return 0;
}

namespace {
const char* const kHttpErrors[] = {
    N_("No answer from {1} (the secure connection stalled; this console's TLS may not support the server)."),
    N_("No answer from {1}: {2}."),
    N_("No answer from {1} ({2})."),
    N_("No answer from {1}."),
    N_("A secure connection to {1} failed: {2}."),
    N_("A secure connection to {1} could not be made ({2})."),
    N_("The request to {1} failed: {2}."),
    N_("Could not find the server {1}."),
    N_("Could not connect to {1}."),
    N_("Could not send the request to {1}."),
    N_("The connection to {1} stalled and was closed."),
    N_("Could not create the request ({1})."),
    N_("Cancelled."),
    N_("The connection closed early."),
    N_("The network library could not start."),
    N_("Could not start a connection."),
    N_("Could not start a secure connection."),
    N_("Could not open a connection."),
    N_("Could not send the request."),
    N_("The server did not answer with HTTP."),
    N_("The network is not available."),
    N_("Invalid address."),
    N_("PKG Manager is closing."),
    N_("HTTPS is not available in the host build."),
};

bool match_template(const std::string& pattern, const std::string& text, std::vector<std::string>& out) {
    out.clear();
    size_t p = 0, t = 0;
    for (;;) {
        const size_t hole = pattern.find('{', p);
        const std::string literal = pattern.substr(p, hole == std::string::npos ? std::string::npos : hole - p);
        if (hole == std::string::npos) return text.size() - t == literal.size() && text.compare(t, std::string::npos, literal) == 0;
        if (text.compare(t, literal.size(), literal) != 0) return false;
        t += literal.size();
        p = pattern.find('}', hole);
        if (p == std::string::npos) return false;
        ++p;
        const size_t next = pattern.find('{', p);
        const std::string after = pattern.substr(p, next == std::string::npos ? std::string::npos : next - p);
        size_t end;
        if (next == std::string::npos) {
            if (text.size() < t + after.size() || text.compare(text.size() - after.size(), after.size(), after) != 0)
                return false;
            end = text.size() - after.size();
        } else {
            end = after.empty() ? std::string::npos : text.find(after, t);
        }
        if (end == std::string::npos || end <= t) return false;
        out.push_back(text.substr(t, end - t));
        t = end;
    }
}
}

std::string translate_http_error(const std::string& error) {
    std::vector<std::string> parts;
    for (const char* pattern : kHttpErrors) {
        if (!match_template(pattern, error, parts)) continue;
        if (parts.empty()) return lib::T(pattern);
        if (parts.size() == 1) return lib::Tf(pattern, {parts[0]});
        return lib::Tf(pattern, {parts[0], parts[1]});
    }
    return lib::T(error);
}

std::string describe_failure(const HttpResponse& r) {
    if (r.status == 401) return lib::T("The server asked for a sign-in, or rejected the one in config.json's HTTP headers (401).");
    if (r.status == 403) return lib::T("The server refused access (403). Check the account's permissions.");
    if (r.status == 404) return lib::T("The server has no such page (404).");
    if (r.status >= 500) return lib::Tf("The server had an internal error ({1}).", {std::to_string(r.status)});
    if (r.status > 0 && !r.ok()) return lib::Tf("The server answered with status {1}.", {std::to_string(r.status)});
    if (!r.error.empty()) return translate_http_error(r.error);
    return lib::T("No response from the server. Check the address and the network connection.");
}

bool http_skip_verification() { return t_skip_verification; }

const char* const kHttpStopped = "Stopped.";

const std::function<bool()>& http_stop_check() {
    static const std::function<bool()> none;
    return t_stop ? *t_stop : none;
}

bool http_stop_requested() { return t_stop && *t_stop && (*t_stop)(); }

bool http_wait_in_slices(pal::Clock& clock, const std::function<bool(int slice_ms)>& ready, int timeout_ms) {
    const uint64_t start = clock.now_ms();
    for (;;) {
        if (http_stop_requested()) return false;
        const uint64_t waited = clock.now_ms() - start;
        if (waited >= (uint64_t)timeout_ms) return false;
        if (ready((int)std::min<uint64_t>(250, timeout_ms - waited))) return true;
    }
}

}
