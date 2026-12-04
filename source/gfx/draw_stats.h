#pragma once
#include <stdint.h>

namespace gfx::draw_stats {

enum Kind { kImages, kText, kFills, kLookups, kBackdrop, kMeasure, kShapes, kKinds };
struct Counter {
    uint64_t us = 0, calls = 0;
};

extern thread_local bool g_on;
extern Counter g_counters[kKinds];
extern thread_local int g_depth;
extern uint64_t g_blended_px, g_solid_px;
extern bool g_trace;
extern uint64_t g_trace_min;
uint64_t clock_us();

class Scope {
public:
    explicit Scope(Kind kind) : kind_(kind) {
        if (g_on && g_depth++ == 0) started_ = clock_us();
    }
    ~Scope() {
        if (!g_on) return;
        if (--g_depth == 0) {
            g_counters[kind_].us += clock_us() - started_;
            ++g_counters[kind_].calls;
        }
    }
    Scope(const Scope&) = delete;
    Scope& operator=(const Scope&) = delete;

private:
    Kind kind_;
    uint64_t started_ = 0;
};

enum Section {
    kSecScreen,
    kSecChrome,
    kSecLayers,
    kSecPictures,
    kSecTiles,
    kSecPlaceholders,
    kSecStatus,
    kSecAhead,
    kSecBackdrop,
    kSections
};
extern Counter g_sections[kSections];

class SectionScope {
public:
    explicit SectionScope(Section s) : s_(s) {
        if (g_on) started_ = clock_us();
    }
    ~SectionScope() {
        if (!g_on || !started_) return;
        g_sections[s_].us += clock_us() - started_;
        ++g_sections[s_].calls;
    }
    SectionScope(const SectionScope&) = delete;
    SectionScope& operator=(const SectionScope&) = delete;

private:
    Section s_;
    uint64_t started_ = 0;
};

void begin(bool on);

}
