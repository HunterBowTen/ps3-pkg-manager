#include "gfx/draw_stats.h"

#include "pal/services.h"

namespace gfx::draw_stats {

thread_local bool g_on = false;
Counter g_counters[kKinds];
Counter g_sections[kSections];
thread_local int g_depth = 0;
uint64_t g_blended_px = 0, g_solid_px = 0;
bool g_trace = false;
uint64_t g_trace_min = 20000;

uint64_t clock_us() { return pal::clock().now_us(); }

void begin(bool on) {
    g_on = on;
    g_depth = 0;
    for (auto& c : g_counters) c = {};
    for (auto& c : g_sections) c = {};
    g_blended_px = g_solid_px = 0;
}

}
