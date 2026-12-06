#include <stdio.h>
#include <string.h>

#include <vector>

#include "core/audio_synth.h"
#include "core/log.h"

#define MINIMP3_IMPLEMENTATION
#define MINIMP3_NO_SIMD
#include "minimp3/minimp3.h"

namespace lib {
namespace audio {

namespace {

constexpr int kFade = kRate / 50;

struct Stream {
    std::vector<uint8_t> bytes;
    mp3dec_t decoder{};
    size_t offset = 0;
    int rate = 0;
    int length = 0;
    int at = 0;
    mp3d_sample_t pcm[MINIMP3_MAX_SAMPLES_PER_FRAME];
    int pcm_count = 0;
    int pcm_at = 0;
    int channels = 1;
    float previous = 0.f;
    float current = 0.f;
    double phase = 0.0;

    void rewind() {
        mp3dec_init(&decoder);
        offset = 0;
        at = 0;
        pcm_count = 0;
        pcm_at = 0;
        previous = current = 0.f;
        phase = 0.0;
    }

    bool refill() {
        while (offset < bytes.size()) {
            mp3dec_frame_info_t info{};
            const int samples =
                mp3dec_decode_frame(&decoder, bytes.data() + offset, (int)(bytes.size() - offset), pcm, &info);
            if (info.frame_bytes == 0) break;
            offset += (size_t)info.frame_bytes;
            if (samples > 0) {
                channels = info.channels > 0 ? info.channels : 1;
                pcm_count = samples;
                pcm_at = 0;
                return true;
            }
        }
        return false;
    }

    float next_source_sample() {
        if (pcm_at >= pcm_count && !refill()) return 0.f;
        float sum = 0.f;
        for (int c = 0; c < channels; ++c) sum += (float)pcm[pcm_at * channels + c];
        ++pcm_at;
        return sum / (32768.f * (float)channels);
    }

    float next() {
        const double step = (double)rate / kRate;
        phase += step;
        while (phase >= 1.0) {
            phase -= 1.0;
            previous = current;
            current = next_source_sample();
        }
        return previous + (current - previous) * (float)phase;
    }
};

Stream g_mood;

bool scan(const std::vector<uint8_t>& bytes, int& rate, long long& samples) {
    mp3dec_t decoder;
    mp3dec_init(&decoder);
    size_t offset = 0, framed = 0;
    int frames = 0;
    rate = 0;
    samples = 0;
    while (offset < bytes.size()) {
        mp3dec_frame_info_t info{};
        const int n = mp3dec_decode_frame(&decoder, bytes.data() + offset, (int)(bytes.size() - offset), nullptr, &info);
        if (info.frame_bytes == 0) break;
        offset += (size_t)info.frame_bytes;
        if (n <= 0) continue;
        if (rate == 0) rate = info.hz;
        if (info.hz != rate) return false;
        framed += (size_t)info.frame_bytes;
        samples += n;
        ++frames;
    }
    return frames >= 10 && rate >= 8000 && framed * 10 >= bytes.size() * 9;
}

}

bool load_mood(const std::string& path) {
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) {
        LOG("audio: no Mood piece at %s", path.c_str());
        return false;
    }
    std::vector<uint8_t> bytes;
    uint8_t chunk[16384];
    size_t n;
    while ((n = fread(chunk, 1, sizeof chunk, f)) > 0 && bytes.size() < 16u * 1024 * 1024)
        bytes.insert(bytes.end(), chunk, chunk + n);
    fclose(f);
    int rate = 0;
    long long samples = 0;
    if (!scan(bytes, rate, samples)) {
        LOG("audio: %s is not a music file of ours", path.c_str());
        return false;
    }
    const long long length = samples * kRate / rate;
    if (length <= 2 * kFade) return false;
    g_mood.bytes.swap(bytes);
    g_mood.rate = rate;
    g_mood.length = (int)length;
    g_mood.rewind();
    LOG("audio: mood, %.1f s, %zu KB", (double)length / kRate, g_mood.bytes.size() / 1024);
    return true;
}

namespace synth {

bool mood_loaded() { return g_mood.length > 0; }

void mood_reset() {
    if (g_mood.length > 0) g_mood.rewind();
}

void mood_render(float* out, int frames, float gain) {
    const int length = g_mood.length;
    if (length == 0) return;
    for (int i = 0; i < frames; ++i) {
        if (g_mood.at >= length) g_mood.rewind();
        const int at = g_mood.at;
        float g = gain;
        if (at < kFade) g *= (float)at / kFade;
        else if (at >= length - kFade) g *= (float)(length - 1 - at) / kFade;
        const float sample = g * g_mood.next();
        out[2 * i] += sample;
        out[2 * i + 1] += sample;
        ++g_mood.at;
    }
}

}
}
}
