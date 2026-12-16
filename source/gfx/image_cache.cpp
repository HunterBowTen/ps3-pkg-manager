#include "gfx/image_cache.h"
#include "gfx/canvas.h"
#include "gfx/draw_stats.h"

#include <math.h>

#include <pthread.h>
#include <stdlib.h>
#include <unistd.h>

#include <atomic>
#include <climits>
#include <list>
#include <map>
#include <set>
#include <memory>

#include "core/fs.h"
#include "core/light_mutex.h"
#include "core/log.h"
#include "core/out_of_memory.h"
#include "core/text.h"
#include "core/worker.h"
#include "pal/services.h"
#include "core/redraw.h"

namespace gfx {

namespace {

constexpr int kMaxDecode = 1600;
constexpr uint64_t kOutOfMemoryPauseMs = 30 * 1000;
constexpr uint64_t kDefaultMaxFileBytes = 64ull * 1024 * 1024;
std::atomic<uint64_t> g_max_file_bytes{kDefaultMaxFileBytes};
std::atomic<int> g_net_loads{6};
std::atomic<int> g_disk_jobs{2};
std::atomic<int> g_keeping{0};
std::atomic<size_t> g_decode_room{SIZE_MAX};
std::atomic<size_t> g_decoding{0};
bool g_short_of_room = false;

bool is_cover(const std::string& source) {
    return lib::starts_with(source, "art:") || lib::starts_with(source, "cover:") ||
           lib::starts_with(source, "abs-cover:") || lib::starts_with(source, "find-cover:") ||
           lib::ends_with(source, "/cover.jpg");
}
size_t g_budget_set = 0;
size_t g_max_entries_set = 0;
size_t budget() { return g_budget_set ? g_budget_set : (size_t)pal::limits().image_budget_bytes; }
size_t max_entries() { return g_max_entries_set ? g_max_entries_set : (size_t)pal::limits().image_max_entries; }
int g_inflight = 0;
std::list<std::string> g_pending;
int g_local_inflight = 0;
std::list<std::string> g_local_pending;
std::atomic<int> g_waiting_count{0};

struct Entry {
    ImageState state = ImageState::Loading;
    std::shared_ptr<Image> original;
    std::map<uint64_t, Image> sized;
    std::set<uint64_t> scaling;
    bool loading = false;
    std::string sized_base;
    std::set<uint64_t> sized_asked;
    uint64_t used = 0;
    uint64_t asked_us = 0;
    int prio = 0;
    bool deferred = false;
    bool shown = false;
    size_t bytes() const {
        size_t n = original ? original->bytes() : 0;
        for (const auto& entry : sized) n += entry.second.bytes();
        return n;
    }
    size_t lent() const {
        size_t n = 0;
        for (const auto& entry : sized)
            if (entry.second.lent_bytes && image_texture_alive(entry.second)) n += entry.second.lent_bytes;
        return n;
    }
};

std::map<std::string, Entry> g_entries;

bool waiting(const std::map<std::string, Entry>::iterator& at) {
    return at != g_entries.end() && at->second.loading && !at->second.original;
}
uint64_t g_clock = 0;
size_t g_bytes = 0;

lib::LightMutex g_loader_lock;
std::vector<std::pair<std::string, LocalLoader>> g_local_loaders;
std::vector<std::pair<std::string, std::function<std::string(const std::string&)>>> g_sized_caches;

struct SizedJob {
    std::string source, path;
    uint64_t k = 0;
    int w = 0, h = 0;
    float density = 1.f;
};
int g_sized_inflight = 0;
std::list<SizedJob> g_sized_pending;

std::string sized_path(const std::string& base, int w, int h, Fit fit) {
    return base + "_" + std::to_string(w) + "x" + std::to_string(h) + (fit == Fit::Cover ? "c" : fit == Fit::Smart ? "s" : "f") +
           ".jpg";
}
uint64_t size_key_of(int w, int h, Fit fit) {
    return ((uint64_t)w << 34) | ((uint64_t)h << 2) | (uint64_t)fit;
}
ImageFetcher g_fetcher;
std::vector<std::pair<std::string, std::function<bool(const std::string&, std::string&)>>> g_prefix_loaders;

struct Timing {
    uint64_t n = 0, sum = 0, max = 0;
    void add(uint64_t us) {
        ++n;
        sum += us;
        max = std::max(max, us);
    }
};
struct LoadStats {
    uint64_t failed = 0;
    Timing queued, fetch, decode, ready;
};
std::map<std::string, LoadStats> g_load_stats;
Timing g_scale_work, g_scale_ready;
uint64_t g_lookups_exact = 0, g_lookups_near = 0, g_lookups_none = 0, g_dropped = 0;
bool g_timing = false;
thread_local bool t_from_cache = false;

std::string source_kind(const std::string& source) {
    if (lib::starts_with(source, "http://") || lib::starts_with(source, "https://")) return "http";
    const size_t colon = source.find(':'), slash = source.find('/');
    if (colon != std::string::npos && colon > 0 && (slash == std::string::npos || colon < slash))
        return source.substr(0, colon);
    return "file";
}

constexpr uint64_t kSpareAfter = 2000;

void recount() {
    g_bytes = 0;
    for (const auto& entry : g_entries) g_bytes += entry.second.bytes();
}

void evict(size_t room_wanted = 0) {
    size_t lent = 0;
    for (const auto& entry : g_entries) lent += entry.second.lent();
    for (size_t turns = g_entries.size(); turns > 0; --turns) {
        if (!((g_bytes + lent + room_wanted > budget() || g_entries.size() > max_entries()) && g_entries.size() > 1))
            break;
        auto oldest = g_entries.end();
        bool oldest_spare = false;
        for (auto it = g_entries.begin(); it != g_entries.end(); ++it) {
            const Entry& e = it->second;
            if (e.loading || e.used == g_clock) continue;
            const bool spare = !e.shown && e.used + kSpareAfter < g_clock;
            if (oldest == g_entries.end() || (spare && !oldest_spare) ||
                (spare == oldest_spare && e.used < oldest->second.used)) {
                oldest = it;
                oldest_spare = spare;
            }
        }
        if (oldest == g_entries.end()) break;
        const size_t bytes = oldest->second.bytes();
        g_bytes -= std::min(g_bytes, bytes);
        lent -= std::min(lent, oldest->second.lent());
        g_entries.erase(oldest);
    }
    const size_t held = g_bytes + lent;
    g_decode_room = budget() > held ? budget() - held : 0;
}

size_t decode_need(const std::string& data, int max_w, int max_h) {
    int w = 0, h = 0;
    if (!image_dimensions(data, w, h) || w <= 0 || h <= 0 || (int64_t)w * h > max_decode_pixels()) return 0;
    const double s = w > max_w || h > max_h ? std::min((double)max_w / w, (double)max_h / h) : 1.0;
    return (size_t)w * h * 4 + (size_t)(w * s + 1) * (size_t)(h * s + 1) * 4;
}

bool book_decode(size_t need) {
    size_t booked = g_decoding.load();
    do {
        if (booked && booked + need > g_decode_room.load()) return false;
    } while (!g_decoding.compare_exchange_weak(booked, booked + need));
    return true;
}

bool waiting_for_room() {
    if (g_short_of_room && g_decoding.load() == 0) g_short_of_room = false;
    return g_short_of_room;
}

int loads_allowed() { return pal::memory().low() ? std::min(2, g_net_loads.load()) : g_net_loads.load(); }

bool fetch(const std::string& source, std::string& bytes) {
    {
        std::function<bool(const std::string&, std::string&)> prefixed;
        g_loader_lock.lock();
        for (const auto& [prefix, fn] : g_prefix_loaders)
            if (lib::starts_with(source, prefix)) prefixed = fn;
        g_loader_lock.unlock();
        if (prefixed) return prefixed(source, bytes);
    }
    if (lib::starts_with(source, "http://") || lib::starts_with(source, "https://")) {
        g_loader_lock.lock();
        const ImageFetcher fetch = g_fetcher;
        g_loader_lock.unlock();
        return fetch && fetch(source, bytes);
    }
    return lib::read_file(source, bytes, g_max_file_bytes.load());
}

constexpr uint64_t kStaleAfter = 400;
constexpr size_t kMaxPending = (size_t)kMaxPrefetch + 48;
constexpr int kNetPrefetchMax = 2;

template <class List, class SourceOf>
typename List::iterator next_to_start(List& pending, SourceOf source_of) {
    auto best = pending.end();
    int best_prio = 0;
    for (auto it = pending.begin(); it != pending.end(); ++it) {
        auto at = g_entries.find(source_of(*it));
        const int prio = at == g_entries.end() ? INT_MAX : at->second.prio;
        if (best == pending.end() || prio <= best_prio) {
            best = it;
            best_prio = prio;
        }
    }
    return best;
}
template <class List, class SourceOf>
typename List::iterator farthest(List& pending, SourceOf source_of) {
    auto worst = pending.end();
    int worst_prio = 0;
    for (auto it = pending.begin(); it != pending.end(); ++it) {
        auto at = g_entries.find(source_of(*it));
        const int prio = at == g_entries.end() ? INT_MAX : at->second.prio;
        if (worst == pending.end() || prio > worst_prio) {
            worst = it;
            worst_prio = prio;
        }
    }
    return worst;
}
const std::string& same(const std::string& s) { return s; }

uint64_t name_hash(const std::string& text) {
    uint64_t h = 1469598103934665603ull;
    for (unsigned char ch : text) h = (h ^ ch) * 1099511628211ull;
    return h;
}
struct Misses {
    std::map<uint64_t, uint64_t> until;
    std::set<uint64_t> no_sized;
    uint64_t see_through = 0, not_written = 0, no_folder = 0;
};
Misses& misses() {
    static Misses kept;
    return kept;
}

void note_missing(const std::string& source, uint64_t for_ms) {
    if (misses().until.size() > 20000) misses().until.clear();
    misses().until[name_hash(source)] = draw_stats::clock_us() / 1000 + for_ms;
}
bool known_missing(const std::string& source) {
    auto at = misses().until.find(name_hash(source));
    if (at == misses().until.end()) return false;
    if (draw_stats::clock_us() / 1000 < at->second) return true;
    misses().until.erase(at);
    return false;
}

void finish_load(Entry& e, bool ok, const std::shared_ptr<Image>& image) {
    e.loading = false;
    if (ok) e.original = image;
    e.state = ok || !e.sized.empty() ? ImageState::Ready : ImageState::Failed;
}

void prune_pending(std::list<std::string>& pending, bool downloads) {
    const uint64_t recent = g_clock > kStaleAfter ? g_clock - kStaleAfter : 0;
    for (auto it = pending.begin(); it != pending.end();) {
        auto found = g_entries.find(*it);
        if (!waiting(found)) {
            it = pending.erase(it);
        } else if (found->second.used < recent) {
            g_entries.erase(found);
            ++g_dropped;
            it = pending.erase(it);
        } else if (downloads && found->second.prio > kNetPrefetchMax) {
            found->second.loading = false;
            found->second.deferred = true;
            it = pending.erase(it);
        } else {
            ++it;
        }
    }
    while (pending.size() > kMaxPending) {
        auto drop = farthest(pending, same);
        g_entries.erase(*drop);
        ++g_dropped;
        pending.erase(drop);
    }
}

LocalLoader local_loader_for(const std::string& source) {
    LocalLoader out;
    g_loader_lock.lock();
    for (const auto& [prefix, fn] : g_local_loaders)
        if (lib::starts_with(source, prefix)) out = fn;
    g_loader_lock.unlock();
    return out;
}

std::string sized_base_for(const std::string& source) {
    std::function<std::string(const std::string&)> fn;
    g_loader_lock.lock();
    for (const auto& [prefix, f] : g_sized_caches)
        if (lib::starts_with(source, prefix)) fn = f;
    g_loader_lock.unlock();
    return fn ? fn(source) : "";
}

void pump();
void start_load(const std::string& source);

std::list<SizedJob>::iterator drop_sized(std::list<SizedJob>::iterator it) {
    auto at = g_entries.find(it->source);
    if (at != g_entries.end()) {
        Entry& e = at->second;
        e.sized_asked.erase(it->k);
        if (e.sized_asked.empty() && e.sized.empty() && !e.original && !e.loading && e.state == ImageState::Loading &&
            e.used != g_clock) {
            g_entries.erase(at);
            ++g_dropped;
        }
    }
    return g_sized_pending.erase(it);
}

void pump_sized() {
    const uint64_t recent = g_clock > kStaleAfter ? g_clock - kStaleAfter : 0;
    for (auto it = g_sized_pending.begin(); it != g_sized_pending.end();) {
        auto at = g_entries.find(it->source);
        if (at == g_entries.end() || at->second.used < recent) it = drop_sized(it);
        else ++it;
    }
    auto source_of = [](const SizedJob& j) -> const std::string& { return j.source; };
    while (g_sized_pending.size() > kMaxPending) drop_sized(farthest(g_sized_pending, source_of));
    while (g_sized_inflight < g_disk_jobs.load() && !g_sized_pending.empty()) {
        auto next = next_to_start(g_sized_pending, source_of);
        SizedJob job = std::move(*next);
        g_sized_pending.erase(next);
        if (g_entries.find(job.source) == g_entries.end()) continue;
        ++g_sized_inflight;
        lib::run_async(
            [job]() {
                std::shared_ptr<Image> image;
                std::string bytes;
                const uint64_t t0 = pal::clock().now_us();
                bool ok = false;
                const bool no_memory = lib::ran_out_of_memory([&] {
                    image = std::make_shared<Image>();
                    ok = lib::read_file(job.path, bytes, 4 * 1024 * 1024) && !bytes.empty() &&
                         decode_image(bytes, *image, job.w, job.h) && image->w == job.w && image->h == job.h;
                });
                if (no_memory) {
                    ok = false;
                    image.reset();
                    std::string().swap(bytes);
                    LOG("image: not enough memory for %s", job.path.substr(0, 160).c_str());
                }
                const uint64_t took = pal::clock().now_us() - t0;
                lib::post([job, image, ok, no_memory, took]() {
                    --g_sized_inflight;
                    auto at = g_entries.find(job.source);
                    if (at != g_entries.end()) {
                        Entry& e = at->second;
                        if (g_timing) {
                            LoadStats& st = g_load_stats[source_kind(job.source) + " (kept at its size)"];
                            st.fetch.add(took);
                            if (!ok) ++st.failed;
                            if (ok && e.asked_us) st.ready.add(pal::clock().now_us() - e.asked_us);
                        }
                        if (ok) {
                            image->density = job.density;
                            if (e.sized.size() >= 4 && !e.sized.count(job.k)) e.sized.erase(e.sized.begin());
                            e.sized[job.k] = std::move(*image);
                            if (e.state == ImageState::Loading) e.state = ImageState::Ready;
                            recount();
                            evict();
                            lib::request_redraw();
                        } else if (no_memory) {
                            note_missing(job.source, kOutOfMemoryPauseMs);
                            if (!e.original && !e.loading && e.sized.empty()) e.state = ImageState::Failed;
                        } else {
                            if (misses().no_sized.size() > 20000) misses().no_sized.clear();
                            misses().no_sized.insert(name_hash(job.path));
                            if (!e.original && !e.loading) start_load(job.source);
                        }
                    }
                    pump();
                });
            },
            2);
    }
}

void start_local(const std::string& source, uint64_t asked, LocalLoader loader) {
    ++g_local_inflight;
    lib::run_async(
        [source, asked, loader]() {
            std::string bytes;
            std::shared_ptr<Image> image;
            const int limit = is_cover(source) ? pal::limits().cover_decode_px : kMaxDecode;
            const uint64_t t0 = pal::clock().now_us();
            LocalResult found = LocalResult::Missing;
            uint64_t t1 = t0;
            bool ok = false, no_room = false;
            size_t need = 0, booked = 0;
            const bool no_memory = lib::ran_out_of_memory([&] {
                image = std::make_shared<Image>();
                found = loader(source, bytes);
                t1 = pal::clock().now_us();
                if (found != LocalResult::Found) return;
                need = decode_need(bytes, limit, limit);
                if (!book_decode(need)) {
                    no_room = true;
                    return;
                }
                booked = need;
                ok = decode_image(bytes, *image, limit, limit);
            });
            const uint64_t t2 = pal::clock().now_us();
            if (no_room) {
                image.reset();
                std::string().swap(bytes);
            } else if (no_memory) {
                found = LocalResult::Found;
                ok = false;
                image.reset();
                std::string().swap(bytes);
                LOG("image: not enough memory for %s", source.substr(0, 160).c_str());
            } else if (found == LocalResult::Found && !ok) {
                LOG("image failed: %s", source.substr(0, 160).c_str());
            }
            lib::post([source, image, ok, no_memory, no_room, need, booked, found, asked, t0, t1, t2]() {
                --g_local_inflight;
                if (no_room) {
                    g_short_of_room = true;
                    evict(need);
                    if (waiting(g_entries.find(source))) start_load(source);
                    pump();
                    return;
                }
                auto at = g_entries.find(source);
                if (found == LocalResult::NotLocal) {
                    if (waiting(at)) {
                        g_pending.remove(source);
                        if (at->second.prio > kNetPrefetchMax) {
                            at->second.loading = false;
                            at->second.deferred = true;
                        } else {
                            g_pending.push_back(source);
                        }
                    }
                } else {
                    if (g_timing) {
                        LoadStats& st = g_load_stats[source_kind(source) + " (disk cache)"];
                        if (asked) st.queued.add(t0 - asked);
                        st.fetch.add(t1 - t0);
                        if (found == LocalResult::Found) st.decode.add(t2 - t1);
                        if (!ok) ++st.failed;
                        if (ok && asked) st.ready.add(pal::clock().now_us() - asked);
                    }
                    if (no_memory) note_missing(source, kOutOfMemoryPauseMs);
                    else if (found == LocalResult::Missing) note_missing(source, 10 * 60 * 1000);
                    if (at != g_entries.end()) {
                        finish_load(at->second, ok, image);
                        recount();
                    }
                    g_decoding -= booked;
                    evict();
                    lib::request_redraw();
                }
                pump();
            });
        },
        2);
}

bool g_hold = false;
bool g_pump_posted = false;

void pump() {
    if (g_hold) {
        if (!g_pump_posted) {
            g_pump_posted = true;
            lib::post([]() {
                g_pump_posted = false;
                pump();
            });
        }
        return;
    }
    pump_sized();
    prune_pending(g_local_pending, false);
    prune_pending(g_pending, true);
    while (!waiting_for_room() && g_local_inflight < g_disk_jobs.load() && !g_local_pending.empty()) {
        auto next = next_to_start(g_local_pending, same);
        std::string source = std::move(*next);
        g_local_pending.erase(next);
        auto found = g_entries.find(source);
        if (!waiting(found)) continue;
        LocalLoader loader = local_loader_for(source);
        if (!loader) {
            g_pending.push_back(source);
            continue;
        }
        start_local(source, found->second.asked_us, loader);
    }
    while (!waiting_for_room() && g_inflight < loads_allowed() && !g_pending.empty()) {
        auto next = next_to_start(g_pending, same);
        std::string source = std::move(*next);
        g_pending.erase(next);
        auto found = g_entries.find(source);
        if (!waiting(found)) continue;
        ++g_inflight;
        const uint64_t asked = found->second.asked_us;
        lib::run_async(
            [source, asked]() {
                std::string bytes;
                std::shared_ptr<Image> image;
                const int limit = is_cover(source) ? pal::limits().cover_decode_px : kMaxDecode;
                const uint64_t t0 = pal::clock().now_us();
                t_from_cache = false;
                bool got = false, ok = false, no_room = false;
                size_t need = 0, booked = 0;
                uint64_t t1 = t0;
                const bool no_memory = lib::ran_out_of_memory([&] {
                    image = std::make_shared<Image>();
                    got = fetch(source, bytes);
                    t1 = pal::clock().now_us();
                    if (!got) return;
                    need = decode_need(bytes, limit, limit);
                    if (!book_decode(need)) {
                        no_room = true;
                        return;
                    }
                    booked = need;
                    ok = decode_image(bytes, *image, limit, limit);
                });
                const bool cached = t_from_cache;
                const uint64_t t2 = pal::clock().now_us();
                if (no_room) {
                    image.reset();
                    std::string().swap(bytes);
                } else if (no_memory) {
                    ok = false;
                    image.reset();
                    std::string().swap(bytes);
                    LOG("image: not enough memory for %s", source.substr(0, 160).c_str());
                } else if (!ok) {
                    LOG("image failed: %s", source.substr(0, 160).c_str());
                }
                lib::post([source, image, ok, got, no_memory, no_room, need, booked, cached, asked, t0, t1, t2]() {
                    --g_inflight;
                    if (no_room) {
                        g_short_of_room = true;
                        evict(need);
                        if (waiting(g_entries.find(source))) start_load(source);
                        pump();
                        return;
                    }
                    if (g_timing) {
                        LoadStats& st = g_load_stats[source_kind(source) + (cached ? " (disk cache)" : "")];
                        if (asked) st.queued.add(t0 - asked);
                        st.fetch.add(t1 - t0);
                        if (got) st.decode.add(t2 - t1);
                        if (!ok) ++st.failed;
                        if (ok && asked) st.ready.add(pal::clock().now_us() - asked);
                    }
                    if (no_memory) note_missing(source, kOutOfMemoryPauseMs);
                    else if (got && !ok) note_missing(source, 60 * 1000);
                    auto found = g_entries.find(source);
                    if (found != g_entries.end()) {
                        finish_load(found->second, ok, image);
                        recount();
                    }
                    g_decoding -= booked;
                    evict();
                    pump();
                });
            },
            0);
    }
    g_waiting_count = g_inflight + g_local_inflight + (int)g_pending.size() + (int)g_local_pending.size();
}

void start_load(const std::string& source) {
    g_pending.remove(source);
    g_local_pending.remove(source);
    auto at = g_entries.find(source);
    if (at != g_entries.end()) {
        at->second.loading = true;
        at->second.deferred = false;
    }
    if (local_loader_for(source)) g_local_pending.push_back(source);
    else g_pending.push_back(source);
    pump();
}

Entry& entry(const std::string& source, int prio) {
    auto found = g_entries.find(source);
    if (found != g_entries.end()) {
        Entry& e = found->second;
        e.used = ++g_clock;
        e.prio = prio;
        if (e.deferred && prio <= kNetPrefetchMax) start_load(source);
        return e;
    }
    Entry& e = g_entries[source];
    e.used = ++g_clock;
    e.prio = prio;
    e.asked_us = g_timing ? pal::clock().now_us() : 0;
    if (known_missing(source)) {
        e.state = ImageState::Failed;
        return e;
    }
    e.sized_base = sized_base_for(source);
    if (e.sized_base.empty()) start_load(source);
    return e;
}

bool g_counting = true;
void count_lookup(uint64_t& lookups) {
    if (g_counting) ++lookups;
}

size_t lent_now() {
    size_t lent = 0;
    for (const auto& entry : g_entries) lent += entry.second.lent();
    return lent;
}

void drop_lost(Entry& e) {
    for (auto it = e.sized.begin(); it != e.sized.end();) {
        if (it->second.lent_bytes && (it->second.pixels_wanted || !image_texture_alive(it->second))) {
            e.sized_asked.erase(it->first);
            it = e.sized.erase(it);
        } else {
            ++it;
        }
    }
    if (e.sized.empty() && !e.original && !e.loading && e.state == ImageState::Ready) e.state = ImageState::Loading;
}

const Image* lend(Image& img) {
    if (img.texture_only && !img.pixels_wanted && !img.lent_bytes && !img.px.empty() && image_texture_alive(img)) {
        img.lent_bytes = img.bytes();
        g_bytes -= std::min(g_bytes, img.lent_bytes);
        std::vector<uint32_t>().swap(img.px);
    }
    return &img;
}

enum class Use { Prefetch, Pixels, Texture };

const Image* hand_out(Image& img, Use use) {
    if (use == Use::Texture) img.texture_only = true;
    else if (use == Use::Pixels) img.pixels_wanted = true;
    return lend(img);
}

const Image* lookup(const std::string& source, int lw, int lh, Fit fit, int prio, Use use) {
    if (source.empty() || lw <= 0 || lh <= 0) return nullptr;
    Entry& e = entry(source, prio);
    if (!g_hold) e.shown = true;
    drop_lost(e);
    const float density = render_scale();
    const int w = std::max(1, (int)lroundf(lw * density)), h = std::max(1, (int)lroundf(lh * density));
    const uint64_t size_key = size_key_of(w, h, fit);
    if (!e.sized_base.empty()) {
        auto kept = e.sized.find(size_key);
        if (kept != e.sized.end()) {
            count_lookup(g_lookups_exact);
            return hand_out(kept->second, use);
        }
        if (!e.original && e.sized_asked.insert(size_key).second) {
            std::string path = sized_path(e.sized_base, w, h, fit);
            if (misses().no_sized.count(name_hash(path))) {
                if (!e.loading && e.state == ImageState::Loading) start_load(source);
            } else {
                g_sized_pending.push_back({source, std::move(path), size_key, w, h, density});
                pump();
            }
        }
    }
    if (e.state != ImageState::Ready || !e.original) {
        const Image* nearest = nullptr;
        long best = 0;
        for (const auto& copy : e.sized) {
            const long d = labs((long)copy.second.w - w) + labs((long)copy.second.h - h);
            if (!nearest || d < best) {
                nearest = &copy.second;
                best = d;
            }
        }
        if (nearest) {
            count_lookup(g_lookups_near);
            return nearest;
        }
        if (e.state == ImageState::Loading) count_lookup(g_lookups_none);
        return nullptr;
    }
    if (e.original->w == w && e.original->h == h) {
        count_lookup(g_lookups_exact);
        e.original->density = density;
        return e.original.get();
    }
    const uint64_t k = size_key;
    auto found = e.sized.find(k);
    if (found != e.sized.end()) {
        count_lookup(g_lookups_exact);
        return hand_out(found->second, use);
    }
    if (e.scaling.insert(k).second) {
        const std::shared_ptr<Image> original = e.original;
        const uint64_t asked = g_timing ? pal::clock().now_us() : 0;
        const std::string keep = e.sized_base.empty() ? "" : sized_path(e.sized_base, w, h, fit);
        lib::run_async(
            [source, original, k, w, h, fit, density, asked, keep]() {
                const uint64_t t0 = pal::clock().now_us();
                std::shared_ptr<Image> scaled;
                uint64_t work = 0;
                bool kept = false;
                const bool no_memory = lib::ran_out_of_memory([&] {
                    scaled = std::make_shared<Image>(fit == Fit::Cover   ? cover_image(*original, w, h)
                                                     : fit == Fit::Smart ? smart_image(*original, w, h)
                                                                         : fit_image(*original, w, h));
                    scaled->density = density;
                    work = pal::clock().now_us() - t0;
                    std::string jpeg;
                    if (!keep.empty() && scaled->opaque && !scaled->empty()) {
                        struct Turn {
                            bool mine = g_keeping.fetch_add(1) < g_disk_jobs.load();
                            ~Turn() { --g_keeping; }
                        } turn;
                        if (turn.mine && encode_jpeg(*scaled, 90, jpeg)) {
                            lib::make_dirs(lib::parent_dir(keep));
                            kept = lib::write_file_atomic(keep, jpeg);
                        }
                    }
                });
                if (no_memory) {
                    LOG("image: not enough memory to resize %s", source.substr(0, 160).c_str());
                    return;
                }
                const bool see_through = !scaled->opaque;
                lib::post([source, original, k, scaled, asked, work, kept, keep, see_through]() {
                    if (kept) misses().no_sized.erase(name_hash(keep));
                    else if (keep.empty()) ++misses().no_folder;
                    else if (see_through) ++misses().see_through;
                    else ++misses().not_written;
                    if (g_timing && asked) {
                        g_scale_work.add(work);
                        g_scale_ready.add(pal::clock().now_us() - asked);
                    }
                    auto at = g_entries.find(source);
                    if (at == g_entries.end() || at->second.original != original) return;
                    Entry& entry = at->second;
                    entry.scaling.erase(k);
                    if (entry.sized.size() >= 4) {
                        g_bytes -= std::min(g_bytes, entry.sized.begin()->second.bytes());
                        entry.sized.erase(entry.sized.begin());
                    }
                    g_bytes += scaled->bytes();
                    entry.sized[k] = std::move(*scaled);
                    if (kept && entry.scaling.empty()) {
                        g_bytes -= std::min(g_bytes, original->bytes());
                        entry.original.reset();
                    }
                    evict();
                    lib::request_redraw();
                });
            },
            2);
    }
    count_lookup(g_lookups_near);
    const Image* nearest = nullptr;
    long best = 0;
    for (const auto& copy : e.sized) {
        const Image& img = copy.second;
        const long d = labs((long)img.w - w) + labs((long)img.h - h);
        if (!nearest || d < best) {
            nearest = &img;
            best = d;
        }
    }
    return nearest;
}

}

const Image* image_get(const std::string& source, int lw, int lh, Fit fit) {
    draw_stats::Scope timed(draw_stats::kLookups);
    return lookup(source, lw, lh, fit, 0, Use::Pixels);
}

const Image* image_get_texture(const std::string& source, int lw, int lh, Fit fit) {
    draw_stats::Scope timed(draw_stats::kLookups);
    return lookup(source, lw, lh, fit, 0, Use::Texture);
}

void image_prefetch(const std::string& source, int lw, int lh, Fit fit, int distance) {
    draw_stats::Scope timed(draw_stats::kLookups);
    g_counting = false;
    g_hold = true;
    lookup(source, lw, lh, fit, std::max(1, distance), Use::Prefetch);
    g_counting = true;
    g_hold = false;
}

const Image* image_peek(const std::string& source, int lw, int lh, Fit fit) {
    draw_stats::Scope timed(draw_stats::kLookups);
    if (source.empty() || lw <= 0 || lh <= 0) return nullptr;
    auto found = g_entries.find(source);
    if (found == g_entries.end()) return nullptr;
    Entry& e = found->second;
    e.used = ++g_clock;
    drop_lost(e);
    const float density = render_scale();
    const int w = std::max(1, (int)lroundf(lw * density)), h = std::max(1, (int)lroundf(lh * density));
    const uint64_t size_key = size_key_of(w, h, fit);
    auto kept = e.sized.find(size_key);
    if (kept != e.sized.end()) return &kept->second;
    if (e.original && e.original->w == w && e.original->h == h) {
        e.original->density = density;
        return e.original.get();
    }
    const Image* nearest = nullptr;
    long best = 0;
    for (const auto& copy : e.sized) {
        const long d = labs((long)copy.second.w - w) + labs((long)copy.second.h - h);
        if (!nearest || d < best) {
            nearest = &copy.second;
            best = d;
        }
    }
    return nearest;
}

ImageState image_state(const std::string& source) {
    auto found = g_entries.find(source);
    return found == g_entries.end() ? ImageState::Loading : found->second.state;
}

void image_natural_size(const std::string& source, int& w, int& h) {
    w = h = 0;
    auto found = g_entries.find(source);
    if (found != g_entries.end() && found->second.original) {
        w = found->second.original->w;
        h = found->second.original->h;
    }
}

void image_register_sized_cache(const std::string& prefix, std::function<std::string(const std::string&)> base) {
    g_loader_lock.lock();
    g_sized_caches.emplace_back(prefix, std::move(base));
    g_loader_lock.unlock();
}

void image_register_local_loader(const std::string& prefix, LocalLoader loader) {
    g_loader_lock.lock();
    g_local_loaders.emplace_back(prefix, std::move(loader));
    g_loader_lock.unlock();
}

void image_register_prefix_loader(const std::string& prefix,
                                  std::function<bool(const std::string&, std::string&)> loader) {
    g_loader_lock.lock();
    g_prefix_loaders.emplace_back(prefix, std::move(loader));
    g_loader_lock.unlock();
}

void images_forget(const std::string& prefix) {
    for (auto it = g_entries.begin(); it != g_entries.end();) {
        if (lib::starts_with(it->first, prefix)) it = g_entries.erase(it);
        else ++it;
    }
    misses().until.clear();
    misses().no_sized.clear();
    recount();
}

size_t images_memory() { return g_bytes; }

size_t images_count() { return g_entries.size(); }

void image_set_fetcher(ImageFetcher fetch) {
    g_loader_lock.lock();
    g_fetcher = std::move(fetch);
    g_loader_lock.unlock();
}

void image_set_load_limits(int net_loads, int disk_jobs) {
    g_net_loads = net_loads > 0 ? net_loads : 6;
    g_disk_jobs = disk_jobs > 0 ? disk_jobs : 2;
}

void image_set_decode_limits(int64_t max_pixels, uint64_t max_file_bytes) {
    set_max_decode_pixels(max_pixels);
    g_max_file_bytes = max_file_bytes ? max_file_bytes : kDefaultMaxFileBytes;
}

size_t images_decoding() { return g_decoding.load(); }

void image_set_limits(size_t budget_bytes, size_t entries) {
    g_budget_set = budget_bytes;
    g_max_entries_set = entries;
    evict();
}

int images_waiting() { return g_waiting_count; }

void image_urgent(const std::string& source) {
    if (source.empty()) return;
    auto found = g_entries.find(source);
    if (found == g_entries.end()) return;
    found->second.prio = -1;
    pump();
}

namespace {
std::string timing_text(const char* name, const Timing& t) {
    char out[96];
    snprintf(out, sizeof out, "%s %.0f/%.0f ms", name, t.n ? t.sum / 1000.0 / t.n : 0.0, t.max / 1000.0);
    return out;
}
}

void image_timing_enable(bool on) { g_timing = on; }
void image_note_from_cache() { t_from_cache = true; }

std::vector<std::string> image_timing_take() {
    std::vector<std::string> lines;
    for (const auto& [kind, st] : g_load_stats) {
        char head[160];
        snprintf(head, sizeof head, "images from %s: %llu loaded, %llu failed; avg/max ", kind.c_str(),
                 (unsigned long long)(st.fetch.n - st.failed), (unsigned long long)st.failed);
        lines.push_back(head + timing_text("waiting", st.queued) + ", " + timing_text("fetch", st.fetch) + ", " +
                        timing_text("decode", st.decode) + ", " + timing_text("asked to ready", st.ready));
    }
    const uint64_t asked = g_lookups_exact + g_lookups_near + g_lookups_none;
    if (asked || g_scale_work.n) {
        char line[320];
        snprintf(line, sizeof line,
                 "images drawn: %llu asked for, %llu%% ready at their size, %llu%% another size or not yet, %llu%% "
                 "still loading; %llu sizes made (avg/max %.0f/%.0f ms work, %.0f/%.0f ms asked to ready); %llu "
                 "waiting loads dropped; %u in memory (%u KB), %d loading, %u queued, %u KB decoding",
                 (unsigned long long)asked, (unsigned long long)(asked ? g_lookups_exact * 100 / asked : 0),
                 (unsigned long long)(asked ? g_lookups_near * 100 / asked : 0),
                 (unsigned long long)(asked ? g_lookups_none * 100 / asked : 0), (unsigned long long)g_scale_work.n,
                 g_scale_work.n ? g_scale_work.sum / 1000.0 / g_scale_work.n : 0.0, g_scale_work.max / 1000.0,
                 g_scale_ready.n ? g_scale_ready.sum / 1000.0 / g_scale_ready.n : 0.0, g_scale_ready.max / 1000.0,
                 (unsigned long long)g_dropped, (unsigned)g_entries.size(), (unsigned)(g_bytes / 1024), g_inflight,
                 (unsigned)g_pending.size(), (unsigned)(g_decoding.load() / 1024));
        lines.push_back(line);
        Misses& m = misses();
        snprintf(line, sizeof line,
                 "images not kept at their size: %llu see-through, %llu not written, %llu with no cache folder; %u "
                 "remembered as missing, %u as having no kept size; %u KB held only as textures",
                 (unsigned long long)m.see_through, (unsigned long long)m.not_written, (unsigned long long)m.no_folder,
                 (unsigned)m.until.size(), (unsigned)m.no_sized.size(), (unsigned)(lent_now() / 1024));
        lines.push_back(line);
        m.see_through = m.not_written = m.no_folder = 0;
    }
    g_load_stats.clear();
    g_scale_work = g_scale_ready = {};
    g_lookups_exact = g_lookups_near = g_lookups_none = g_dropped = 0;
    return lines;
}

}
