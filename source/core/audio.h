#pragma once
#include <stdint.h>

#include <string>

namespace pal {
class AudioOut;
}

namespace lib {
namespace audio {

constexpr int kRate = 48000;

enum class Sfx : uint8_t {
    Move,
    Adjust,
    Select,
    Back,
    Tab,
    Key,
    Queued,
    Done,
    Error,
    Count
};

enum class Track : uint8_t { Off, Mood, Fantasy, Crystal, MusicBox, Lofi, NightDrive, PixelQuest, Ambient, Chiptune, Count };
Track track_from_name(const std::string& name);
const char* track_name(Track t);
const char* track_label(Track t);
Track next_track(Track t, int step);

bool load_mood(const std::string& path);

void start(pal::AudioOut* out);
void stop();

void play(Sfx s);
void set_effects(bool on);
void set_track(Track t);
void set_music_volume(int percent);
void set_muted(bool muted);

void render(float* out, int frames);

}
}
