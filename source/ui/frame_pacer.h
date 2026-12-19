#pragma once
#include <stdint.h>

#include <string>
#include <vector>

namespace ui {

class FramePacer {
public:
    static constexpr int kCalmMs = 33;
    static constexpr uint64_t kDrawLimitUs = 10000;
    static constexpr int kRecentFrames = 60;
    static constexpr int kSlowFramesToFallBack = 3;
    static constexpr uint64_t kLongestGapUs = 250000;
    static constexpr int kVblankLeadMs = 1;
    static constexpr int kDimmedIntervalMs = 1000;
    static constexpr uint8_t kDimAlpha = 170;

    void set_vblank_ms(int ms) { vblank_ms_ = ms; }
    int vblank_ms() const { return vblank_ms_; }
    bool smooth() const { return smooth_; }
    int interval_ms(bool moving) const;
    int input_interval_ms() const;

    bool note_draw(uint64_t draw_us, std::string& change);
    void note_shown(uint64_t now_us, bool moving);
    std::string take_report();

    void set_dim_after_ms(uint64_t ms) { dim_after_ms_ = ms; }
    uint64_t dim_after_ms() const { return dim_after_ms_; }
    bool note_activity(uint64_t now_ms);
    bool dimmed(uint64_t now_ms) const;
    uint64_t dim_started_ms() const { return last_activity_ms_ + dim_after_ms_; }
    uint64_t idle_ms(uint64_t now_ms) const { return now_ms > last_activity_ms_ ? now_ms - last_activity_ms_ : 0; }
    uint64_t dimmed_frames() const { return dimmed_frames_; }
    void note_dimmed_frame() { ++dimmed_frames_; }

private:
    int vblank_ms_ = 0;
    bool smooth_ = true;
    uint64_t recent_[kRecentFrames] = {};
    int recent_count_ = 0, recent_next_ = 0, since_change_ = 0;

    uint64_t last_shown_us_ = 0;
    bool last_moving_ = false;
    uint64_t moving_frames_ = 0, calm_frames_ = 0, moving_us_ = 0, slow_frames_ = 0, fallbacks_ = 0;
    uint64_t draw_max_us_ = 0;
    std::vector<uint32_t> intervals_us_;

    uint64_t dim_after_ms_ = 0;
    uint64_t last_activity_ms_ = 0;
    bool activity_seen_ = false;
    uint64_t dimmed_frames_ = 0;
};

}
