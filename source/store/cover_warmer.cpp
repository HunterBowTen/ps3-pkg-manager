#include "store/cover_warmer.h"

#include <algorithm>
#include <atomic>
#include <mutex>
#include <thread>

#include "core/fs.h"
#include "core/log.h"
#include "core/worker.h"
#include "gfx/image_cache.h"
#include "pal/services.h"
#include "store/covers.h"
#include "store/prefetch.h"
#include "core/redraw.h"

namespace store::cover_warmer {

namespace {

constexpr uint64_t kQuietAfterInputMs = 1500;
constexpr int kBatch = 24;

std::mutex g_lock;
Category g_category = Category::Games;
std::shared_ptr<const std::vector<int>> g_order;
size_t g_focus = 0;
uint64_t g_view_generation = 0;
std::vector<bool> g_checked;
Progress g_progress;
std::atomic<bool> g_started{false};
std::atomic<bool> g_stopping{false};
std::atomic<int> g_busy{0};
std::atomic<int> g_threads{kParallel};
std::atomic<int> g_batch{kBatch};
std::atomic<int> g_pause_ms{0};

size_t next_position(size_t focus) {
    const size_t n = g_checked.size();
    for (size_t step = 0; step < n; ++step) {
        const size_t at = (focus + step) % n;
        if (!g_checked[at]) return at;
    }
    return std::string::npos;
}

bool sources_of(Category category, std::shared_ptr<const std::vector<int>> order, const std::vector<size_t>& positions,
                std::vector<std::string>& out) {
    auto box = std::make_shared<std::pair<std::atomic<bool>, std::vector<std::string>>>();
    box->first = false;
    lib::post([box, category, order, positions] {
        const auto cat = catalog();
        if (cat && cat->loaded()) {
            const auto& items = cat->items(category);
            for (size_t p : positions) {
                const int index = p < order->size() ? (*order)[p] : -1;
                box->second.push_back(index >= 0 && (size_t)index < items.size() ? cover_source(items[index]) : "");
            }
        }
        box->first = true;
    });
    for (int waited = 0; !box->first; waited += 20) {
        if (waited > 10000) return false;
        pal::clock().sleep_ms(20);
    }
    out = std::move(box->second);
    return out.size() == positions.size();
}

bool quiet() {
    const uint64_t calm = std::max<uint64_t>(kQuietAfterInputMs, (uint64_t)g_pause_ms.load());
    return pal::clock().now_ms() - prefetch::last_input_ms() >= calm && !pal::memory().low() &&
           !prefetch::progress().running && gfx::images_waiting() == 0;
}

void run() {
    pal::threads().set_background_priority();
    uint64_t logged_fetched = 0;
    while (!g_stopping) {
        if (!quiet()) {
            pal::clock().sleep_ms(300);
            continue;
        }
        uint64_t free_bytes = 0;
        if (lib::free_space(pal::storage().data_root(), free_bytes) && free_bytes < prefetch::kMinFreeBytes) {
            LOG("covers: automatic caching stopped: less than 1 GB free on the hard disk");
            return;
        }
        Category category;
        std::shared_ptr<const std::vector<int>> order;
        std::vector<size_t> positions;
        uint64_t generation;
        {
            std::lock_guard<std::mutex> lock(g_lock);
            category = g_category;
            order = g_order;
            generation = g_view_generation;
            if (order) {
                const size_t batch = (size_t)std::max(1, g_batch.load());
                for (size_t at; positions.size() < batch && (at = next_position(g_focus)) != std::string::npos;) {
                    g_checked[at] = true;
                    positions.push_back(at);
                }
            }
        }
        if (positions.empty()) {
            pal::clock().sleep_ms(1000);
            continue;
        }
        std::vector<std::string> sources;
        if (!sources_of(category, order, positions, sources)) {
            std::lock_guard<std::mutex> lock(g_lock);
            if (generation == g_view_generation)
                for (size_t p : positions) g_checked[p] = false;
            continue;
        }
        std::atomic<size_t> next{0};
        std::atomic<size_t> done{0}, fetched{0};
        std::vector<char> finished(sources.size(), 0);
        const auto work = [&] {
            pal::threads().set_background_priority();
            for (size_t i; (i = next++) < sources.size();) {
                bool changed;
                {
                    std::lock_guard<std::mutex> lock(g_lock);
                    changed = generation != g_view_generation;
                }
                if (changed || g_stopping || !quiet()) break;
                const std::string& source = sources[i];
                if (!source.empty()) {
                    ++g_busy;
                    const bool had = cover_cached(source);
                    cache_picture(source);
                    if (!had && cover_cached(source)) ++fetched;
                    --g_busy;
                }
                finished[i] = 1;
                ++done;
            }
        };
        if (g_threads.load() <= 1) {
            work();
        } else {
            static lib::ThreadTeam* team = new lib::ThreadTeam(kParallel);
            if (team->run(work) == 0) work();
        }
        {
            std::lock_guard<std::mutex> lock(g_lock);
            if (generation == g_view_generation) {
                for (size_t i = 0; i < positions.size(); ++i)
                    if (!finished[i]) g_checked[positions[i]] = false;
                g_progress.checked += done;
            }
            g_progress.fetched += fetched;
            if (g_progress.fetched >= logged_fetched + 50 ||
                (g_progress.checked == g_progress.total && g_progress.fetched > logged_fetched)) {
                logged_fetched = g_progress.fetched;
                LOG("covers: automatic caching: %lu of %lu titles looked at, %lu covers downloaded",
                    (unsigned long)g_progress.checked, (unsigned long)g_progress.total,
                    (unsigned long)g_progress.fetched);
            }
        }
        if (fetched) lib::request_redraw();
        for (int waited = 0; waited < g_pause_ms.load() && !g_stopping; waited += 100) pal::clock().sleep_ms(100);
    }
}

}

void set_view(Category category, std::shared_ptr<const std::vector<int>> order, size_t focus) {
    if (!order) return;
    {
        std::lock_guard<std::mutex> lock(g_lock);
        if (category != g_category || order != g_order) {
            g_category = category;
            g_order = order;
            g_checked.assign(order->size(), false);
            ++g_view_generation;
            g_progress.checked = 0;
            g_progress.total = order->size();
        }
        g_focus = std::min(focus, order->empty() ? 0 : order->size() - 1);
    }
    if (!g_stopping && !g_started.exchange(true)) lib::start_thread(run);
}


void set_pace(int threads, int batch, int pause_ms) {
    g_threads = threads > 0 ? threads : kParallel;
    g_batch = batch > 0 ? batch : kBatch;
    g_pause_ms = std::max(0, pause_ms);
}

void stop() { g_stopping = true; }

bool busy() { return g_busy > 0; }

Progress progress() {
    std::lock_guard<std::mutex> lock(g_lock);
    return g_progress;
}

}
