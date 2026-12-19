#include <string>

#include "store/catalog.h"
#include "test.h"
#include "ui/frame_pacer.h"

using ui::FramePacer;

TEST(frame_pacer_paces_one_vblank_only_while_moving) {
    FramePacer p;
    CHECK(p.interval_ms(true) == 0 && p.interval_ms(false) == 0);
    p.set_vblank_ms(16);
    CHECK(p.interval_ms(true) == 15);
    CHECK(p.interval_ms(false) == FramePacer::kCalmMs);
    CHECK(p.input_interval_ms() == 15);
    p.set_vblank_ms(20);
    CHECK(p.interval_ms(true) == 19 && p.interval_ms(false) == FramePacer::kCalmMs);
}

TEST(frame_pacer_ignores_a_single_slow_draw) {
    FramePacer p;
    p.set_vblank_ms(16);
    std::string change;
    for (int i = 0; i < 200; ++i) {
        const uint64_t us = i % 70 == 5 ? 33000 : 600;
        CHECK(!p.note_draw(us, change));
    }
    CHECK(p.smooth());
    CHECK(p.interval_ms(true) == 15);
}

TEST(frame_pacer_keeps_scrolling_smooth_through_spaced_out_cover_loads) {
    FramePacer p;
    p.set_vblank_ms(16);
    std::string change;
    for (int i = 0; i < 180; ++i) CHECK(!p.note_draw(i % 10 == 0 ? 24000 : 5000, change));
    CHECK(p.smooth());
    for (int i = 0; i < 60; ++i) p.note_draw(i % 3 == 0 ? 15000 : 5000, change);
    CHECK(!p.smooth());
    for (int i = 0; i < 12; ++i) p.note_draw(5000, change);
    CHECK(p.smooth());
}

TEST(frame_pacer_falls_back_to_30_and_says_why) {
    FramePacer p;
    p.set_vblank_ms(16);
    std::string change;
    CHECK(!p.note_draw(11000, change));
    CHECK(!p.note_draw(500, change));
    CHECK(!p.note_draw(14000, change));
    CHECK(!p.note_draw(9500, change));
    CHECK(p.note_draw(10500, change));
    CHECK(!p.smooth());
    CHECK(p.interval_ms(true) == FramePacer::kCalmMs);
    CHECK(change.find("30 fps") != std::string::npos);
    CHECK(change.find("3 of the last 5") != std::string::npos);
    CHECK(change.find("14.0 ms") != std::string::npos);
}

TEST(frame_pacer_returns_to_60_after_a_clean_window) {
    FramePacer p;
    p.set_vblank_ms(16);
    std::string change;
    for (int i = 0; i < 3; ++i) p.note_draw(20000, change);
    CHECK(!p.smooth());
    int changed_at = -1;
    for (int i = 0; i < 2 * FramePacer::kRecentFrames; ++i) {
        change.clear();
        if (p.note_draw(1000, change)) {
            changed_at = i;
            break;
        }
    }
    CHECK(changed_at == FramePacer::kRecentFrames - 1);
    CHECK(p.smooth());
    CHECK(change.find("60 fps") != std::string::npos);
}

TEST(frame_pacer_reports_moving_frames_and_the_99th_percentile) {
    FramePacer p;
    p.set_vblank_ms(16);
    uint64_t t = 1000000;
    p.note_shown(t, true);
    for (int i = 0; i < 99; ++i) {
        t += 16700;
        p.note_shown(t, true);
    }
    t += 33400;
    p.note_shown(t, true);
    t += 500000;
    p.note_shown(t, true);
    t += 33000;
    p.note_shown(t, false);
    const std::string r = p.take_report();
    CHECK(r.find("60 fps while moving") != std::string::npos);
    CHECK(r.find("102 frames") != std::string::npos);
    CHECK(r.find("p99 33.4 ms") != std::string::npos);
    CHECK(r.find("max 33.4 ms") != std::string::npos);
    CHECK(r.find("1 frames over one vblank") != std::string::npos);
    CHECK(r.find("1 calm frames") != std::string::npos);
    const std::string empty = p.take_report();
    CHECK(empty.find("0 frames, 0.0 a second") != std::string::npos);
}

TEST(frame_pacer_dims_after_the_idle_time_and_wakes_on_input) {
    ui::FramePacer p;
    p.note_activity(1000);
    CHECK(!p.dimmed(1000 + 600000));
    p.set_dim_after_ms(120000);
    CHECK(!p.dimmed(1000 + 119999));
    CHECK(p.dimmed(1000 + 120000));
    CHECK(p.dim_started_ms() == 121000);
    CHECK(p.note_activity(200000));
    CHECK(!p.dimmed(200001));
    CHECK(!p.note_activity(200002));
    p.set_dim_after_ms(0);
    CHECK(!p.dimmed(10000000));
}

TEST(idle_dim_choices_cycle_and_unknown_values_fall_back) {
    CHECK(store::idle_dim_choice(5) == 5);
    CHECK(store::idle_dim_choice(7) == store::kDefaultIdleDimMinutes);
    CHECK(store::next_idle_dim(0, 1) == 2);
    CHECK(store::next_idle_dim(30, 1) == 0);
    CHECK(store::next_idle_dim(0, -1) == 30);
    CHECK(store::next_idle_dim(10, -1) == 5);
}
