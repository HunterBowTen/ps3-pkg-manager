#include <stdio.h>
#include <string.h>

#include <vector>

#include "core/audio_synth.h"
#include "core/log.h"

namespace lib {
namespace audio {

namespace {

const int16_t kSteps[89] = {
    7,     8,     9,     10,    11,    12,    13,    14,    16,    17,    19,    21,    23,    25,    28,
    31,    34,    37,    41,    45,    50,    55,    60,    66,    73,    80,    88,    97,    107,   118,
    130,   143,   157,   173,   190,   209,   230,   253,   279,   307,   337,   371,   408,   449,   494,
    544,   598,   658,   724,   796,   876,   963,   1060,  1166,  1282,  1411,  1552,  1707,  1878,  2066,
    2272,  2499,  2749,  3024,  3327,  3660,  4026,  4428,  4871,  5358,  5894,  6484,  7132,  7845,  8630,
    9493,  10442, 11487, 12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794, 32767};
const int8_t kIndexMove[8] = {-1, -1, -1, -1, 2, 4, 6, 8};
constexpr int kFade = kRate / 50;

struct Channel {
    int predictor = 0, index = 0;
    float next(int code) {
        const int step = kSteps[index];
        int delta = step >> 3;
        if (code & 4) delta += step;
        if (code & 2) delta += step >> 1;
        if (code & 1) delta += step >> 2;
        predictor += code & 8 ? -delta : delta;
        if (predictor > 32767) predictor = 32767;
        if (predictor < -32768) predictor = -32768;
        index += kIndexMove[code & 7];
        if (index < 0) index = 0;
        if (index > 88) index = 88;
        return (float)predictor * (1.f / 32768.f);
    }
};

std::vector<uint8_t> g_codes;
Channel g_left, g_right;
int g_at = 0;

uint32_t be32(const uint8_t* p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }

}

bool load_mood(const std::string& path) {
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) {
        LOG("audio: no Mood piece at %s", path.c_str());
        return false;
    }
    uint8_t header[16];
    bool ok = fread(header, 1, sizeof header, f) == sizeof header && memcmp(header, "PKGMADP1", 8) == 0 &&
              be32(header + 8) == (uint32_t)kRate;
    const uint32_t frames = ok ? be32(header + 12) : 0;
    std::vector<uint8_t> codes;
    if (ok && frames > 2u * kFade && frames < 64u * 1024 * 1024) {
        codes.resize(frames);
        ok = fread(codes.data(), 1, frames, f) == frames;
    } else {
        ok = false;
    }
    fclose(f);
    if (!ok) {
        LOG("audio: %s is not a music file of ours", path.c_str());
        return false;
    }
    g_codes.swap(codes);
    LOG("audio: mood, %.1f s", (double)frames / kRate);
    return true;
}

namespace synth {

bool mood_loaded() { return !g_codes.empty(); }

void mood_reset() {
    g_left = Channel();
    g_right = Channel();
    g_at = 0;
}

void mood_render(float* out, int frames, float gain) {
    const int length = (int)g_codes.size();
    if (length == 0) return;
    const uint8_t* codes = g_codes.data();
    for (int i = 0; i < frames; ++i) {
        if (g_at >= length) mood_reset();
        const uint8_t byte = codes[g_at];
        float g = gain;
        if (g_at < kFade) g *= (float)g_at / kFade;
        else if (g_at >= length - kFade) g *= (float)(length - 1 - g_at) / kFade;
        out[2 * i] += g * g_left.next(byte >> 4);
        out[2 * i + 1] += g * g_right.next(byte & 15);
        ++g_at;
    }
}

}
}
}
