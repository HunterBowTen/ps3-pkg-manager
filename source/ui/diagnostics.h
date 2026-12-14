#pragma once
#include <stdint.h>

#include <string>

#include "gfx/canvas.h"
#include "pal/services.h"

namespace ui {

struct Context;

enum class DiagnosticsMode { Off, Compact, Full };
DiagnosticsMode diagnostics_mode(const std::string& name);
const char* diagnostics_name(DiagnosticsMode mode);
const char* diagnostics_label(DiagnosticsMode mode);
DiagnosticsMode next_diagnostics(DiagnosticsMode mode, int step);

class Diagnostics {
public:
    static constexpr int kHistory = 60;
    static constexpr uint64_t kSampleMs = 1000;
    static constexpr uint64_t kDefaultBudgetUs = 16667;
    static constexpr int kMovingFps = 5;
    static constexpr int kWarmC = 70, kHotC = 78;

    struct Reading {
        int fps = 0;
        uint64_t draw_us = 0;
        uint64_t budget_us = kDefaultBudgetUs;
        int load_percent = 0;
        pal::Vitals vitals;
        uint64_t free_memory = UINT64_MAX;
        uint64_t download_bps = 0;
    };

    void note_frame(uint64_t draw_us);
    bool due(uint64_t now_ms) const { return now_ms - sampled_ms_ >= kSampleMs; }
    void sample(uint64_t now_ms, int vblank_ms, const pal::Vitals& vitals, uint64_t free_memory, uint64_t download_bps);
    const Reading& reading() const { return reading_; }
    int history(uint64_t out[kHistory]) const;

private:
    Reading reading_;
    uint64_t sampled_ms_ = 0;
    uint64_t frames_ = 0, draw_sum_us_ = 0;
    uint64_t recent_[kHistory] = {};
    int recent_count_ = 0, recent_next_ = 0;
};

int draw_diagnostics_strip(gfx::Canvas& c, const Context& ctx, int right, int cy);
void draw_diagnostics_panel(gfx::Canvas& c, const Context& ctx);

}
