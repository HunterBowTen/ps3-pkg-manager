#pragma once
#include <stdint.h>

#include "core/audio.h"

namespace lib {
namespace audio {
namespace synth {

void init_tables();

extern float g_sine[4096];
inline float sine(uint32_t phase) { return g_sine[phase >> 20]; }
inline uint32_t phase_step(float hz) { return (uint32_t)(hz * (4294967296.0f / kRate)); }
extern float g_note_hz[128];

inline uint32_t hash(uint32_t x) {
    x ^= x >> 16;
    x *= 0x7feb352dU;
    x ^= x >> 15;
    x *= 0x846ca68bU;
    x ^= x >> 16;
    return x;
}

void music_reset(Track t);
void music_render(float* out, int frames, float gain);

void songs_init();
bool song_reset(Track t);
void song_render(float* out, int frames, float gain);

bool mood_loaded();
void mood_reset();
void mood_render(float* out, int frames, float gain);

}
}
}
