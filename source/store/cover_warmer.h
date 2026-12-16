#pragma once
#include <stddef.h>

#include <memory>
#include <vector>

#include "store/catalog.h"

namespace store::cover_warmer {

constexpr int kParallel = 2;

void set_view(Category category, std::shared_ptr<const std::vector<int>> order, size_t focus);
void set_pace(int threads, int batch, int pause_ms);
void stop();
bool busy();

struct Progress {
    size_t checked = 0, total = 0;
    size_t fetched = 0;
};
Progress progress();

}
