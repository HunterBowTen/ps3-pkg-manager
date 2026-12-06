#include "core/audio.h"

#include <math.h>
#include <string.h>

#include <algorithm>
#include <atomic>
#include <vector>

#include "core/audio_synth.h"
#include "core/i18n.h"
#include "core/log.h"
#include "core/worker.h"
#include "pal/services.h"

namespace lib {
namespace audio {

using synth::g_note_hz;

namespace {
const char* const kTrackNames[(int)Track::Count] = {"off",        "mood",      "fantasy", "crystal", "musicbox",
                                                    "lofi",       "nightdrive", "pixelquest", "ambient", "chiptune"};
const char* const kTrackLabels[(int)Track::Count] = {N_("Off"),         N_("Mood"),  N_("Fantasy"),
                                                     N_("Crystal"),     N_("Music box"),   N_("Lo-fi"),
                                                     N_("Night drive"), N_("Pixel quest"), N_("Ambient"),
                                                     N_("Chiptune")};
}

Track track_from_name(const std::string& name) {
    for (int i = 0; i < (int)Track::Count; ++i)
        if (name == kTrackNames[i]) return (Track)i;
    return Track::Ambient;
}

const char* track_name(Track t) { return kTrackNames[(int)(t < Track::Count ? t : Track::Ambient)]; }
const char* track_label(Track t) { return kTrackLabels[(int)(t < Track::Count ? t : Track::Ambient)]; }

Track next_track(Track t, int step) {
    const int n = (int)Track::Count;
    return (Track)((((int)t + step) % n + n) % n);
}

namespace {

constexpr float kTwoPi = 6.28318530718f;

struct Buffer {
    std::vector<float> data;
    void resize(float seconds) { data.assign((size_t)(seconds * kRate), 0.f); }
    float t(size_t i) const { return (float)i / kRate; }
};

void add_ping(Buffer& b, float at, float hz, float tau, float gain) {
    const size_t start = (size_t)(at * kRate);
    for (size_t i = start; i < b.data.size(); ++i) {
        const float t = (float)(i - start) / kRate;
        const float rise = t < 0.002f ? t / 0.002f : 1.f;
        b.data[i] += gain * rise * expf(-t / tau) * sinf(kTwoPi * hz * t);
    }
}

void add_bell(Buffer& b, float at, float hz, float tau, float gain) {
    const size_t start = (size_t)(at * kRate);
    for (size_t i = start; i < b.data.size(); ++i) {
        const float t = (float)(i - start) / kRate;
        const float rise = t < 0.002f ? t / 0.002f : 1.f;
        const float index = 1.6f * expf(-t / 0.05f);
        b.data[i] += gain * rise * expf(-t / tau) * sinf(kTwoPi * hz * t + index * sinf(kTwoPi * 2 * hz * t));
    }
}

void add_echo(Buffer& b, float delay, float level) {
    const size_t d = (size_t)(delay * kRate);
    for (size_t i = b.data.size(); i-- > d;) b.data[i] += level * b.data[i - d];
}

void finish(Buffer& b) {
    const size_t n = b.data.size(), fade = std::min<size_t>(n, kRate / 200);
    for (size_t i = 0; i < fade; ++i) b.data[n - 1 - i] *= (float)i / fade;
}

void make_effects(Buffer* fx) {
    {
        Buffer& b = fx[(int)Sfx::Move];
        b.resize(0.035f);
        add_ping(b, 0, 1750, 0.007f, 0.42f);
        add_ping(b, 0, 3500, 0.003f, 0.12f);
    }
    {
        Buffer& b = fx[(int)Sfx::Adjust];
        b.resize(0.05f);
        add_ping(b, 0, 1180, 0.012f, 0.42f);
        add_ping(b, 0, 2360, 0.005f, 0.10f);
    }
    {
        Buffer& b = fx[(int)Sfx::Key];
        b.resize(0.03f);
        add_ping(b, 0, 2300, 0.006f, 0.30f);
    }
    {
        Buffer& b = fx[(int)Sfx::Select];
        b.resize(0.3f);
        add_bell(b, 0, g_note_hz[84], 0.075f, 0.40f);
        add_ping(b, 0, g_note_hz[72], 0.03f, 0.22f);
    }
    {
        Buffer& b = fx[(int)Sfx::Back];
        b.resize(0.17f);
        float phase = 0;
        for (size_t i = 0; i < b.data.size(); ++i) {
            const float t = b.t(i);
            const float hz = 500.f + 400.f * expf(-t / 0.04f);
            phase += kTwoPi * hz / kRate;
            const float rise = t < 0.003f ? t / 0.003f : 1.f;
            b.data[i] = 0.36f * rise * expf(-t / 0.045f) * sinf(phase);
        }
    }
    {
        Buffer& b = fx[(int)Sfx::Tab];
        b.resize(0.16f);
        uint32_t seed = 12345;
        float low = 0, lower = 0;
        for (size_t i = 0; i < b.data.size(); ++i) {
            const float t = b.t(i);
            seed = synth::hash(seed + 1);
            const float n = (float)(int32_t)seed / 2147483648.f;
            low += (n - low) * 0.25f;
            lower += (low - lower) * 0.08f;
            const float shape = (t / 0.04f) * expf(1.f - t / 0.04f);
            b.data[i] = 0.55f * shape * (low - lower);
        }
        add_ping(b, 0, 660, 0.02f, 0.20f);
    }
    {
        Buffer& b = fx[(int)Sfx::Queued];
        b.resize(0.55f);
        add_bell(b, 0, g_note_hz[88], 0.14f, 0.28f);
        add_bell(b, 0.09f, g_note_hz[93], 0.18f, 0.28f);
    }
    {
        Buffer& b = fx[(int)Sfx::Done];
        b.resize(1.3f);
        const int notes[4] = {84, 88, 91, 96};
        for (int k = 0; k < 4; ++k) add_bell(b, 0.085f * k, g_note_hz[notes[k]], 0.32f, 0.22f);
        add_echo(b, 0.19f, 0.28f);
    }
    {
        Buffer& b = fx[(int)Sfx::Error];
        b.resize(0.34f);
        for (int k = 0; k < 2; ++k) {
            const float hz = g_note_hz[k == 0 ? 69 : 65], at = 0.13f * k;
            for (int h = 1; h <= 5; h += 2) add_ping(b, at, hz * h, 0.07f, 0.22f / h);
        }
    }
    for (int i = 0; i < (int)Sfx::Count; ++i) finish(fx[i]);
}

struct Voice {
    const float* data = nullptr;
    int length = 0, at = 0;
    Sfx sfx = Sfx::Count;
};

constexpr int kVoices = 8;
constexpr int kQueue = 32;
constexpr float kEffectsGain = 0.55f;
constexpr float kMusicGain = 0.55f;
constexpr float kFadeStep = 1.f / (0.6f * kRate);

Buffer g_fx[(int)Sfx::Count];
std::atomic<bool> g_ready{false};
std::atomic<bool> g_preparing{false};
pal::AudioOut* g_out = nullptr;
bool g_running = false;

std::atomic<bool> g_effects{false};
std::atomic<int> g_track{(int)Track::Off};
std::atomic<int> g_volume{50};
std::atomic<bool> g_muted{false};
uint8_t g_queue[kQueue];
std::atomic<uint32_t> g_queue_head{0}, g_queue_tail{0};

Voice g_voices[kVoices];
int g_playing_track = (int)Track::Off;
float g_music_level = 0;
float g_master = 0;
float g_dc_in[2] = {0, 0}, g_dc_out[2] = {0, 0};
constexpr float kDcPole = 0.9995f;

void start_voice(Sfx s) {
    const Buffer& b = g_fx[(int)s];
    if (b.data.empty()) return;
    const bool tick = s == Sfx::Move || s == Sfx::Adjust || s == Sfx::Key;
    Voice* v = nullptr;
    if (tick)
        for (Voice& x : g_voices)
            if (x.data && x.sfx == s) v = &x;
    if (!v)
        for (Voice& x : g_voices)
            if (!x.data) {
                v = &x;
                break;
            }
    if (!v) {
        v = &g_voices[0];
        for (Voice& x : g_voices)
            if (x.length - x.at < v->length - v->at) v = &x;
    }
    v->data = b.data.data();
    v->length = (int)b.data.size();
    v->at = 0;
    v->sfx = s;
}

void prepare() {
    synth::init_tables();
    make_effects(g_fx);
    g_ready.store(true, std::memory_order_release);
    LOG("audio: sounds ready");
}

}

void start(pal::AudioOut* out) {
    if (!g_preparing.exchange(true)) {
        if (!out || !lib::start_thread(prepare)) prepare();
    }
    if (!out || g_running) return;
    g_out = out;
    g_running = out->start(render);
    LOG("audio: %s", g_running ? "playing" : "no sound output");
}

void stop() {
    if (!g_running) return;
    g_running = false;
    g_out->stop();
    LOG("audio: stopped");
}

void play(Sfx s) {
    if (!g_ready.load(std::memory_order_acquire) || !g_effects.load(std::memory_order_relaxed) || s >= Sfx::Count) return;
    const uint32_t head = g_queue_head.load(std::memory_order_relaxed);
    if (head - g_queue_tail.load(std::memory_order_acquire) >= (uint32_t)kQueue) return;
    g_queue[head % kQueue] = (uint8_t)s;
    g_queue_head.store(head + 1, std::memory_order_release);
}

void set_effects(bool on) { g_effects.store(on); }
void set_track(Track t) { g_track.store((int)t); }
void set_music_volume(int percent) { g_volume.store(percent < 0 ? 0 : percent > 100 ? 100 : percent); }
void set_muted(bool muted) { g_muted.store(muted); }

void render(float* out, int frames) {
    memset(out, 0, sizeof(float) * 2 * (size_t)frames);
    if (!g_ready.load(std::memory_order_acquire)) return;
    const uint32_t head = g_queue_head.load(std::memory_order_acquire);
    uint32_t tail = g_queue_tail.load(std::memory_order_relaxed);
    for (; tail != head; ++tail) start_voice((Sfx)g_queue[tail % kQueue]);
    g_queue_tail.store(tail, std::memory_order_release);

    const int wanted = g_track.load(std::memory_order_relaxed);
    float target = wanted == (int)Track::Off ? 0.f : kMusicGain * (float)g_volume.load(std::memory_order_relaxed) / 100.f;
    if (wanted != g_playing_track) {
        target = 0;
        if (g_music_level <= 0) {
            g_playing_track = wanted;
            synth::music_reset((Track)wanted);
        }
    }
    const float master_target = g_muted.load(std::memory_order_relaxed) ? 0.f : 1.f;
    const float step = kFadeStep * frames;
    const float level_from = g_music_level;
    if (g_music_level < target) g_music_level = std::min(target, g_music_level + step * kMusicGain);
    else if (g_music_level > target) g_music_level = std::max(target, g_music_level - step * kMusicGain);
    const float master_from = g_master;
    if (g_master < master_target) g_master = std::min(master_target, g_master + step);
    else if (g_master > master_target) g_master = std::max(master_target, g_master - step);
    if (g_playing_track != (int)Track::Off && (level_from > 0 || g_music_level > 0))
        synth::music_render(out, frames, 0.5f * (level_from + g_music_level));
    for (int i = 0; i < frames; ++i)
        for (int ch = 0; ch < 2; ++ch) {
            const float x = out[2 * i + ch];
            const float y = x - g_dc_in[ch] + kDcPole * g_dc_out[ch];
            g_dc_in[ch] = x;
            g_dc_out[ch] = fabsf(y) < 1e-6f ? 0.f : y;
            out[2 * i + ch] = g_dc_out[ch];
        }

    for (Voice& v : g_voices) {
        if (!v.data) continue;
        const int n = std::min(frames, v.length - v.at);
        const float* src = v.data + v.at;
        for (int i = 0; i < n; ++i) {
            const float s = kEffectsGain * src[i];
            out[2 * i] += s;
            out[2 * i + 1] += s;
        }
        v.at += n;
        if (v.at >= v.length) v.data = nullptr;
    }

    for (int i = 0; i < 2 * frames; ++i) {
        const float g = master_from + (g_master - master_from) * (float)(i / 2) / frames;
        float s = out[i] * g;
        if (s > 1.f) s = 1.f;
        if (s < -1.f) s = -1.f;
        out[i] = s;
    }
}

}
}
