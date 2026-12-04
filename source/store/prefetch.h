#pragma once
#include <stdint.h>

#include <string>
#include <vector>

#include "store/catalog.h"

namespace store::prefetch {

struct Progress {
    bool running = false;
    size_t done = 0, total = 0;
    uint64_t elapsed_ms = 0;
    std::string note;
};

constexpr int kParallel = 5;

struct Options {
    bool backgrounds = false;
};

bool start(const std::vector<Category>& categories, Options options = {});
void stop();
Progress progress();
void note_input();
uint64_t last_input_ms();

bool cache_title(Item item, std::vector<std::pair<std::string, lib::Json>>& pending, const Options& options = {});

constexpr uint64_t kMinFreeBytes = 1024ull * 1024 * 1024;

}
