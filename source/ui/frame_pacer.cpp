#include "ui/frame_pacer.h"

#include <stdio.h>

#include <algorithm>

namespace ui {

int FramePacer::interval_ms(bool moving) const {
    if (vblank_ms_ <= 0) return 0;
    if (moving && smooth_) return input_interval_ms();
    return std::max(kCalmMs, vblank_ms_);
}

int FramePacer::input_interval_ms() const { return vblank_ms_ > kVblankLeadMs ? vblank_ms_ - kVblankLeadMs : vblank_ms_; }

bool FramePacer::note_draw(uint64_t draw_us, std::string& change) {
    draw_max_us_ = std::max(draw_max_us_, draw_us);
    recent_[recent_next_] = draw_us;
    recent_next_ = (recent_next_ + 1) % kRecentFrames;
    recent_count_ = std::min(recent_count_ + 1, kRecentFrames);
    ++since_change_;
    int slow = 0;
    uint64_t longest = 0;
    for (int i = 0; i < recent_count_; ++i) {
        if (recent_[i] > kDrawLimitUs) ++slow;
        longest = std::max(longest, recent_[i]);
    }
    char text[200];
    if (smooth_ && slow >= kSlowFramesToFallBack) {
        smooth_ = false;
        since_change_ = 0;
        ++fallbacks_;
        snprintf(text, sizeof text,
                 "30 fps while moving: drawing took over %d ms in %d of the last %d frames (longest %.1f ms)",
                 (int)(kDrawLimitUs / 1000), slow, recent_count_, longest / 1000.0);
        change = text;
        return true;
    }
    if (!smooth_ && slow == 0 && since_change_ >= kRecentFrames) {
        smooth_ = true;
        since_change_ = 0;
        snprintf(text, sizeof text, "60 fps while moving again: the last %d frames each drew in under %d ms (longest %.1f ms)",
                 kRecentFrames, (int)(kDrawLimitUs / 1000), longest / 1000.0);
        change = text;
        return true;
    }
    return false;
}

void FramePacer::note_shown(uint64_t now_us, bool moving) {
    if (moving) ++moving_frames_;
    else ++calm_frames_;
    if (moving && last_moving_ && last_shown_us_ && now_us > last_shown_us_ && now_us - last_shown_us_ < kLongestGapUs) {
        const uint64_t gap = now_us - last_shown_us_;
        moving_us_ += gap;
        intervals_us_.push_back((uint32_t)gap);
        if (vblank_ms_ > 0 && gap > (uint64_t)vblank_ms_ * 1000 + vblank_ms_ * 250) ++slow_frames_;
    }
    last_shown_us_ = now_us;
    last_moving_ = moving;
}

std::string FramePacer::take_report() {
    char text[400];
    std::vector<uint32_t> sorted;
    sorted.swap(intervals_us_);
    std::sort(sorted.begin(), sorted.end());
    double avg = 0;
    for (uint32_t v : sorted) avg += v;
    if (!sorted.empty()) avg /= (double)sorted.size();
    const uint32_t p99 = sorted.empty() ? 0 : sorted[std::min(sorted.size() - 1, sorted.size() * 99 / 100)];
    const uint32_t longest = sorted.empty() ? 0 : sorted.back();
    const double seconds = moving_us_ / 1e6;
    snprintf(text, sizeof text,
             "pacing: %s while moving (vblank %d ms); moving %.1f s, %llu frames, %.1f a second; frame interval avg %.1f ms, "
             "p99 %.1f ms, max %.1f ms; %llu frames over one vblank; %llu calm frames; draw max %.1f ms; %llu fallbacks",
             smooth_ ? "60 fps" : "30 fps", vblank_ms_, seconds, (unsigned long long)moving_frames_,
             seconds > 0 ? sorted.size() / seconds : 0.0, avg / 1000.0, p99 / 1000.0, longest / 1000.0,
             (unsigned long long)slow_frames_, (unsigned long long)calm_frames_, draw_max_us_ / 1000.0,
             (unsigned long long)fallbacks_);
    moving_frames_ = calm_frames_ = moving_us_ = slow_frames_ = fallbacks_ = draw_max_us_ = 0;
    return text;
}

bool FramePacer::note_activity(uint64_t now_ms) {
    const bool was_dimmed = dimmed(now_ms);
    last_activity_ms_ = now_ms;
    activity_seen_ = true;
    return was_dimmed;
}

bool FramePacer::dimmed(uint64_t now_ms) const {
    if (!dim_after_ms_ || !activity_seen_) return false;
    return now_ms >= last_activity_ms_ && now_ms - last_activity_ms_ >= dim_after_ms_;
}

}
