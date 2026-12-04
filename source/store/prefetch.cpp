#include "store/prefetch.h"

#include <algorithm>
#include <atomic>
#include <memory>
#include <mutex>
#include <thread>

#include "core/fs.h"
#include "core/log.h"
#include "core/text.h"
#include "core/worker.h"
#include "pal/services.h"
#include "store/covers.h"
#include "store/metadata.h"
#include "core/i18n.h"
#include "core/redraw.h"

namespace store::prefetch {

namespace {

struct State {
    std::mutex lock;
    Progress progress;
    std::atomic<bool> stop{false};
    uint64_t started = 0;
};
std::shared_ptr<State> g_state;
std::atomic<uint64_t> g_last_input{0};
constexpr uint64_t kQuietAfterInputMs = 1500;
std::mutex g_state_lock;

constexpr size_t kChunk = 50;
constexpr size_t kFlushEvery = 25;

void set_note(State& s, const std::string& note) {
    std::lock_guard<std::mutex> lock(s.lock);
    s.progress.note = note;
}

bool copy_chunk(State& s, Category category, size_t from, std::vector<Item>& out) {
    auto box = std::make_shared<std::pair<std::atomic<bool>, std::vector<Item>>>();
    box->first = false;
    lib::post([box, category, from] {
        const auto cat = catalog();
        if (cat && cat->loaded()) {
            const auto& items = cat->items(category);
            for (size_t i = from; i < items.size() && i < from + kChunk; ++i) box->second.push_back(items[i]);
        }
        box->first = true;
    });
    while (!box->first) {
        if (s.stop) return false;
        pal::clock().sleep_ms(20);
    }
    out = std::move(box->second);
    return true;
}

void run(std::shared_ptr<State> state, std::vector<std::pair<Category, size_t>> lists, Options options) {
    pal::threads().set_background_priority();
    State& s = *state;
    std::mutex pending_lock;
    std::vector<std::pair<std::string, lib::Json>> pending;
    const auto flush = [&] {
        if (!pending.empty()) save_game_metadata_batch(pending);
        pending.clear();
    };
    const auto work = [&](std::vector<Item>& chunk, std::atomic<size_t>& next) {
        pal::threads().set_background_priority();
        std::vector<std::pair<std::string, lib::Json>> found;
        for (size_t i; !s.stop && (i = next++) < chunk.size();) {
            bool waited_for_memory = false;
            while (!s.stop && (pal::clock().now_ms() - g_last_input < kQuietAfterInputMs || pal::memory().low())) {
                if (pal::memory().low() && !waited_for_memory) {
                    waited_for_memory = true;
                    set_note(s, N_("Waiting for free memory (leave a page with large pictures)."));
                }
                pal::clock().sleep_ms(200);
            }
            if (waited_for_memory) set_note(s, "");
            while (!cache_title(chunk[i], found, options)) {
                const uint64_t wait = std::max<uint64_t>(store_refusal_ms_left(), 60000);
                set_note(s, lib::Tf("The PlayStation Store asked to slow down: waiting {1} min.", {std::to_string(wait / 60000 + 1)}));
                for (uint64_t waited = 0; waited < wait && !s.stop; waited += 500) pal::clock().sleep_ms(500);
                set_note(s, "");
                if (s.stop) break;
            }
            if (!found.empty()) {
                std::lock_guard<std::mutex> lock(pending_lock);
                for (auto& entry : found) pending.push_back(std::move(entry));
                if (pending.size() >= kFlushEvery) flush();
            }
            found.clear();
            std::lock_guard<std::mutex> lock(s.lock);
            ++s.progress.done;
            s.progress.elapsed_ms = pal::clock().now_ms() - s.started;
        }
    };
    std::string stopped;
    lib::ThreadTeam team(kParallel);
    for (const auto& [category, count] : lists) {
        for (size_t from = 0; from < count && stopped.empty(); from += kChunk) {
            uint64_t free_bytes = 0;
            if (lib::free_space(pal::storage().data_root(), free_bytes) && free_bytes < kMinFreeBytes) {
                stopped = N_("Stopped: less than 1 GB free on the hard disk.");
                break;
            }
            std::vector<Item> chunk;
            if (!copy_chunk(s, category, from, chunk)) break;
            if (chunk.empty()) break;
            std::atomic<size_t> next{0};
            const std::function<void()> round = [&] { work(chunk, next); };
            if (team.run(round) == 0) round();
            if (s.stop) break;
        }
        if (s.stop || !stopped.empty()) break;
    }
    {
        std::lock_guard<std::mutex> lock(pending_lock);
        flush();
    }
    std::lock_guard<std::mutex> lock(s.lock);
    s.progress.running = false;
    s.progress.elapsed_ms = pal::clock().now_ms() - s.started;
    s.progress.note = !stopped.empty() ? stopped : s.stop ? N_("Stopped. Start it again to continue.") : N_("Finished.");
    LOG("prefetch: %s %lu of %lu titles", s.progress.note.c_str(), (unsigned long)s.progress.done,
        (unsigned long)s.progress.total);
    lib::request_redraw();
}

}

bool cache_title(Item item, std::vector<std::pair<std::string, lib::Json>>& pending, const Options& options) {
    const lib::Json saved = load_game_metadata(item);
    apply_metadata(item, saved);
    if (needs_game_metadata(item) && !saved["quick_checked"].boolean()) {
        MetadataResult found = auto_game_metadata(item, true);
        if (found.retry_later && store_refusal_ms_left() > 0) return false;
        if (found.fields.size() > 0) {
            pending.emplace_back(metadata_key(item), found.fields);
            apply_metadata(item, found.fields);
        }
    }
    cache_picture(cover_source(item));
    int thumbs = 0;
    for (const auto* list : {&item.details().screenshots, &item.details().artwork})
        for (const std::string& picture : *list) {
            if (lib::starts_with(picture, "pkg:") && !options.backgrounds) continue;
            if (thumbs++ < 6) cache_picture(thumbnail_source(picture, kThumbWidth, kThumbHeight));
        }
    return true;
}

bool start(const std::vector<Category>& categories, Options options) {
    std::lock_guard<std::mutex> lock(g_state_lock);
    if (g_state && g_state->progress.running) return false;
    const auto cat = catalog();
    if (!cat || !cat->loaded()) return false;
    auto state = std::make_shared<State>();
    std::vector<std::pair<Category, size_t>> lists;
    for (Category c : categories) {
        lists.emplace_back(c, cat->items(c).size());
        state->progress.total += cat->items(c).size();
    }
    state->progress.running = true;
    state->started = pal::clock().now_ms();
    g_state = state;
    LOG("prefetch: caching %lu titles", (unsigned long)state->progress.total);
    lib::start_thread([state, lists, options] { run(state, lists, options); });
    return true;
}

void note_input() { g_last_input = pal::clock().now_ms(); }
uint64_t last_input_ms() { return g_last_input; }

void stop() {
    std::lock_guard<std::mutex> lock(g_state_lock);
    if (g_state) g_state->stop = true;
}

Progress progress() {
    std::shared_ptr<State> state;
    {
        std::lock_guard<std::mutex> lock(g_state_lock);
        state = g_state;
    }
    if (!state) return {};
    std::lock_guard<std::mutex> lock(state->lock);
    return state->progress;
}

}
