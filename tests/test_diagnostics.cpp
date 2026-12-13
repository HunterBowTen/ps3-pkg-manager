#include "test.h"
#include "ui/diagnostics.h"

using ui::Diagnostics;
using ui::DiagnosticsMode;

TEST(diagnostics_mode_names_round_trip_and_unknown_is_off) {
    CHECK(ui::diagnostics_mode("compact") == DiagnosticsMode::Compact);
    CHECK(ui::diagnostics_mode("full") == DiagnosticsMode::Full);
    CHECK(ui::diagnostics_mode("") == DiagnosticsMode::Off);
    CHECK(ui::diagnostics_mode("loud") == DiagnosticsMode::Off);
    CHECK(ui::next_diagnostics(DiagnosticsMode::Full, 1) == DiagnosticsMode::Off);
    CHECK(ui::next_diagnostics(DiagnosticsMode::Off, -1) == DiagnosticsMode::Full);
    CHECK(std::string(ui::diagnostics_name(DiagnosticsMode::Compact)) == "compact");
}

TEST(diagnostics_sample_reports_rate_and_draw_load) {
    Diagnostics d;
    CHECK(d.due(1000));
    d.sample(1000, 16, pal::Vitals(), UINT64_MAX, 0);
    CHECK(!d.due(1500));
    for (int i = 0; i < 60; ++i) d.note_frame(8000);
    pal::Vitals v;
    v.cpu_c = 62;
    d.sample(2000, 16, v, 100, 2048);
    const Diagnostics::Reading& r = d.reading();
    CHECK(r.fps == 60);
    CHECK(r.draw_us == 8000);
    CHECK(r.load_percent == 50);
    CHECK(r.vitals.cpu_c == 62 && r.free_memory == 100 && r.download_bps == 2048);
}

TEST(diagnostics_keeps_the_last_draw_time_while_idle) {
    Diagnostics d;
    d.sample(1000, 0, pal::Vitals(), 0, 0);
    d.note_frame(5000);
    d.sample(2000, 0, pal::Vitals(), 0, 0);
    d.sample(3000, 0, pal::Vitals(), 0, 0);
    CHECK(d.reading().fps == 0);
    CHECK(d.reading().draw_us == 5000);
    CHECK(d.reading().budget_us == Diagnostics::kDefaultBudgetUs);
}

TEST(diagnostics_history_is_oldest_first_and_bounded) {
    Diagnostics d;
    for (int i = 0; i < Diagnostics::kHistory + 5; ++i) d.note_frame((uint64_t)i);
    uint64_t out[Diagnostics::kHistory];
    CHECK(d.history(out) == Diagnostics::kHistory);
    CHECK(out[0] == 5);
    CHECK(out[Diagnostics::kHistory - 1] == (uint64_t)Diagnostics::kHistory + 4);
}
