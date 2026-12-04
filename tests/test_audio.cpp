#include <math.h>

#include <vector>

#include "core/audio.h"
#include "test.h"

namespace {

using lib::audio::Sfx;
using lib::audio::Track;

struct Level {
    float peak = 0;
    double rms = 0;
    bool finite = true;
};

Level listen(float seconds) {
    const int frames = (int)(seconds * lib::audio::kRate);
    std::vector<float> block(2 * 256);
    Level l;
    double sum = 0;
    for (int done = 0; done < frames; done += 256) {
        lib::audio::render(block.data(), 256);
        for (float s : block) {
            if (!std::isfinite(s)) l.finite = false;
            l.peak = std::max(l.peak, fabsf(s));
            sum += (double)s * s;
        }
    }
    l.rms = sqrt(sum / (2.0 * frames));
    return l;
}

void reset() {
    static bool mood = lib::audio::load_mood("assets/music/mood.pkgm");
    CHECK(mood);
    lib::audio::start(nullptr);
    lib::audio::set_effects(false);
    lib::audio::set_track(Track::Off);
    lib::audio::set_muted(false);
    lib::audio::set_music_volume(50);
    listen(1.5f);
}

}

TEST(audio_silent_until_turned_on) {
    reset();
    lib::audio::play(Sfx::Select);
    const Level l = listen(0.5f);
    CHECK(l.finite && l.peak == 0);
}

TEST(audio_every_effect_is_heard) {
    reset();
    lib::audio::set_effects(true);
    for (int i = 0; i < (int)Sfx::Count; ++i) {
        lib::audio::play((Sfx)i);
        const Level l = listen(1.4f);
        CHECK(l.finite);
        CHECK(l.peak > 0.02f);
        CHECK(l.peak <= 1.0f);
    }
}

TEST(audio_ticks_do_not_pile_up) {
    reset();
    lib::audio::set_effects(true);
    float peak = 0;
    std::vector<float> block(2 * 256);
    for (int i = 0; i < 190; ++i) {
        lib::audio::play(Sfx::Move);
        lib::audio::render(block.data(), 256);
        for (float s : block) peak = std::max(peak, fabsf(s));
    }
    lib::audio::play(Sfx::Move);
    const Level one = listen(0.05f);
    CHECK(peak <= one.peak * 1.05f + 0.001f);
}

TEST(audio_tracks_play_in_range) {
    for (int i = 1; i < (int)Track::Count; ++i) {
        const Track t = (Track)i;
        reset();
        lib::audio::set_music_volume(100);
        lib::audio::set_track(t);
        const Level l = listen(40.f);
        CHECK(l.finite);
        CHECK(l.rms > 0.02);
        CHECK(l.peak < 1.0f);
    }
}

TEST(audio_mood_is_the_recording) {
    CHECK(!lib::audio::load_mood("assets/music/missing.pkgm"));
    CHECK(!lib::audio::load_mood("assets/ratings.tsv"));
    reset();
    lib::audio::set_music_volume(100);
    lib::audio::set_track(Track::Mood);
    const Level start = listen(0.02f);
    CHECK(start.peak < 0.3f);
    const Level l = listen(80.f);
    CHECK(l.finite);
    CHECK(l.rms > 0.02);
    CHECK(l.peak < 1.0f);
}

TEST(audio_music_fades_out_and_mutes) {
    reset();
    lib::audio::set_track(Track::Ambient);
    CHECK(listen(4.f).rms > 0.01);
    lib::audio::set_muted(true);
    listen(1.f);
    CHECK(listen(0.5f).peak == 0);
    lib::audio::set_muted(false);
    CHECK(listen(2.f).rms > 0.01);
    lib::audio::set_track(Track::Off);
    listen(1.f);
    CHECK(listen(0.5f).peak == 0);
}

TEST(audio_track_names) {
    for (int i = 0; i < (int)Track::Count; ++i)
        CHECK(lib::audio::track_from_name(lib::audio::track_name((Track)i)) == (Track)i);
    CHECK(lib::audio::track_from_name("") == Track::Ambient);
    CHECK(lib::audio::track_from_name("jazz") == Track::Ambient);
    Track t = Track::Off;
    for (int i = 0; i < (int)Track::Count; ++i) t = lib::audio::next_track(t, 1);
    CHECK(t == Track::Off);
    CHECK(lib::audio::next_track(Track::Off, -1) == Track::Chiptune);
}
