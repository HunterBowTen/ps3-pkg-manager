#include <math.h>
#include <string.h>

#include "core/audio_synth.h"

namespace lib {
namespace audio {
namespace synth {

float g_sine[4096];
float g_note_hz[128];

namespace {
void init_decays();
}

void init_tables() {
    init_decays();
    for (int i = 0; i < 4096; ++i) g_sine[i] = (float)sin(2.0 * M_PI * i / 4096.0);
    for (int n = 0; n < 128; ++n) g_note_hz[n] = (float)(440.0 * pow(2.0, (n - 69) / 12.0));
    songs_init();
}

namespace {

float decay(float seconds) { return (float)exp(-1.0 / (seconds * kRate)); }

constexpr int kAmbStep = 20000;
constexpr int kAmbStepsPerChord = 16;
constexpr int kAmbChords = 4;
constexpr int kAmbChordLen = kAmbStep * kAmbStepsPerChord;
const int kAmbChord[kAmbChords][4] = {{53, 57, 60, 64}, {52, 55, 59, 62}, {50, 53, 57, 64}, {48, 52, 59, 62}};
const int kAmbBass[kAmbChords] = {41, 40, 38, 36};
constexpr float kPadAttack = 2.0f * kRate, kPadRelease = 2.5f * kRate;
constexpr int kEcho = 30000;
constexpr int kBells = 6;

struct Bell {
    uint32_t carrier = 0, mod = 0, step = 0;
    float amp = 0, index = 0, left = 0, right = 0;
};

struct Ambient {
    int64_t pos = 0;
    int step = 0, to_next = 0;
    uint32_t pad_phase[2][4][2];
    uint32_t bass_phase[2];
    uint32_t lfo = 0;
    Bell bells[kBells];
    int next_bell = 0;
    float echo_l[kEcho], echo_r[kEcho];
    int echo_at = 0;
};

constexpr int kChipStep = 6429;
constexpr int kChipBars = 16;
constexpr int H = -1;
const signed char kLead[kChipBars][8] = {
    {76, H, 72, 69, 72, 76, 81, H},  {77, H, 76, 72, 69, H, 72, 74},  {76, H, 79, H, 76, 74, 72, H},
    {74, H, 71, 67, 71, 74, 79, H},  {76, H, 72, 69, 72, 76, 84, H},  {81, H, 77, 72, 77, 81, 84, 81},
    {79, H, 76, 72, 74, 76, 79, 76}, {74, H, H, H, 0, 71, 74, 76},    {77, H, 76, 77, 81, H, 77, H},
    {79, H, 77, 79, 83, H, 79, H},   {76, H, 79, H, 83, 81, 79, 76},  {81, H, H, H, 76, 79, 81, 84},
    {84, H, 81, 77, 72, 77, 81, H},  {83, H, 79, 74, 71, 74, 79, H},  {80, H, 76, 71, 68, 71, 76, 80},
    {76, H, H, H, 0, 68, 71, 74},
};
const signed char kChipChord[kChipBars][3] = {
    {57, 60, 64}, {53, 57, 60}, {60, 64, 67}, {55, 59, 62}, {57, 60, 64}, {53, 57, 60}, {60, 64, 67}, {55, 59, 62},
    {53, 57, 60}, {55, 59, 62}, {52, 55, 59}, {57, 60, 64}, {53, 57, 60}, {55, 59, 62}, {52, 56, 59}, {52, 56, 59},
};

struct Chiptune {
    int step = 0, to_next = 0, loop = 0;
    uint32_t lead_phase = 0, lead_step = 0, vib_phase = 0;
    float lead_amp = 0, lead_level = 0;
    int lead_age = 0;
    bool lead_on = false;
    uint32_t arp_phase = 0, arp_step = 0;
    float arp_amp = 0;
    uint32_t bass_phase = 0, bass_step = 0;
    float bass_amp = 0;
    int bass_gate = 0;
    uint32_t kick_phase = 0;
    float kick_hz = 0, kick_amp = 0, snare_amp = 0, hat_amp = 0;
    uint32_t noise = 1;
    float hat_low = 0, tone_low = 0;
};

Track g_track = Track::Off;
Ambient g_amb;
Chiptune g_chip;
float g_bell_amp_decay, g_bell_index_decay, g_lead_decay, g_lead_release, g_arp_decay, g_kick_decay,
    g_kick_sweep, g_snare_decay, g_hat_decay;
uint32_t g_pad_lfo_step;

void ambient_reset() {
    Ambient& a = g_amb;
    a.pos = 0;
    a.step = 0;
    a.to_next = kAmbStep;
    memset(a.pad_phase, 0, sizeof a.pad_phase);
    a.bass_phase[0] = a.bass_phase[1] = 0;
    a.lfo = 0;
    for (Bell& b : a.bells) b = Bell();
    a.next_bell = 0;
    memset(a.echo_l, 0, sizeof a.echo_l);
    memset(a.echo_r, 0, sizeof a.echo_r);
    a.echo_at = 0;
}

void ambient_step(Ambient& a) {
    const int chord = (a.step / kAmbStepsPerChord) % kAmbChords;
    const uint32_t round = (uint32_t)(a.step / (kAmbStepsPerChord * kAmbChords)) % 8;
    if (a.step < 8) return;
    const uint32_t h = hash((uint32_t)a.step * 2654435761U ^ (round * 0x9E3779B9U) ^ 0x51ED27U);
    const bool on_beat = (a.step & 1) == 0;
    if ((int)(h % 100) >= (on_beat ? 42 : 18)) return;
    int note = kAmbChord[chord][(h >> 8) % 4] + ((h >> 12) & 1 ? 24 : 12);
    if (note > 88) note -= 12;
    Bell& b = a.bells[a.next_bell];
    a.next_bell = (a.next_bell + 1) % kBells;
    const float velocity = 0.55f + 0.45f * (float)((h >> 16) & 255) / 255.f;
    const float pan = -0.6f + 1.2f * (float)((h >> 24) & 255) / 255.f;
    b.step = phase_step(g_note_hz[note]);
    b.carrier = b.mod = 0;
    b.amp = 0.10f * velocity;
    b.index = 2.0f;
    b.left = 0.5f - 0.5f * pan;
    b.right = 0.5f + 0.5f * pan;
}

void ambient_render(float* out, int frames, float gain) {
    Ambient& a = g_amb;
    for (int i = 0; i < frames; ++i) {
        if (a.to_next == 0) {
            ++a.step;
            a.to_next = kAmbStep;
            ambient_step(a);
        }
        --a.to_next;
        const int chord = (a.step / kAmbStepsPerChord) % kAmbChords;
        const int slot = (a.step / kAmbStepsPerChord) & 1;
        const float t = (float)((a.step % kAmbStepsPerChord) * kAmbStep + (kAmbStep - 1 - a.to_next));
        const float in = t < kPadAttack ? t / kPadAttack : 1.f;
        const float out_level = a.pos >= kAmbChordLen && t < kPadRelease ? 1.f - t / kPadRelease : 0.f;
        a.lfo += g_pad_lfo_step;
        const float swell = 0.85f + 0.15f * sine(a.lfo);
        float l = 0, r = 0;
        for (int s = 0; s < 2; ++s) {
            const float level = (s == slot ? in : out_level) * swell;
            if (level <= 0) continue;
            const int c = s == slot ? chord : (chord + kAmbChords - 1) % kAmbChords;
            for (int n = 0; n < 4; ++n) {
                const float hz = g_note_hz[kAmbChord[c][n]];
                uint32_t& pa = a.pad_phase[s][n][0];
                uint32_t& pb = a.pad_phase[s][n][1];
                pa += phase_step(hz * 0.9975f);
                pb += phase_step(hz * 1.0025f);
                const float va = sine(pa) + 0.2f * sine(pa * 2);
                const float vb = sine(pb) + 0.2f * sine(pb * 2);
                l += 0.040f * level * (0.7f * va + 0.3f * vb);
                r += 0.040f * level * (0.3f * va + 0.7f * vb);
            }
            a.bass_phase[s] += phase_step(g_note_hz[kAmbBass[c]]);
            const float bass = 0.10f * level * sine(a.bass_phase[s]);
            l += bass;
            r += bass;
        }
        float bl = 0, br = 0;
        for (Bell& b : a.bells) {
            if (b.amp < 0.0003f) continue;
            b.mod += b.step * 2;
            b.carrier += b.step;
            const float idx = b.index * 683565275.f;
            const float v = b.amp * sine(b.carrier + (uint32_t)(int32_t)(idx * sine(b.mod)));
            b.amp *= g_bell_amp_decay;
            b.index *= g_bell_index_decay;
            bl += v * b.left;
            br += v * b.right;
        }
        const float el = a.echo_l[a.echo_at], er = a.echo_r[a.echo_at];
        a.echo_l[a.echo_at] = (bl + br) * 0.5f + 0.12f * (l + r) * 0.5f + er * 0.42f;
        a.echo_r[a.echo_at] = el * 0.42f;
        if (++a.echo_at == kEcho) a.echo_at = 0;
        out[2 * i] += 2.f * gain * (l + bl + 0.55f * el);
        out[2 * i + 1] += 2.f * gain * (r + br + 0.55f * er);
        ++a.pos;
    }
}

void chip_reset() {
    g_chip = Chiptune();
    g_chip.step = -1;
}

uint32_t noise_bit(Chiptune& c) {
    const uint32_t bit = (c.noise ^ (c.noise >> 1)) & 1;
    c.noise = (c.noise >> 1) | (bit << 14);
    return c.noise & 1;
}

void chip_step(Chiptune& c) {
    ++c.step;
    if (c.step == kChipBars * 16) {
        c.step = 0;
        ++c.loop;
    }
    const int bar = c.step / 16, sixteenth = c.step % 16;
    const signed char* chord = kChipChord[bar];
    if (c.loop > 0 || bar >= 8) {
        static const int kOrder[4] = {0, 1, 2, 1};
        c.arp_step = phase_step(g_note_hz[chord[kOrder[sixteenth % 4]] + 12]);
        c.arp_amp = 0.045f;
    }
    if (sixteenth == 0 || sixteenth == 8 || (sixteenth == 14 && bar % 4 == 3)) {
        c.kick_hz = 150.f;
        c.kick_amp = 0.32f;
        c.kick_phase = 0;
    }
    if (sixteenth == 4 || sixteenth == 12) c.snare_amp = 0.09f;
    if (sixteenth % 4 == 2) c.hat_amp = 0.05f;
    if (sixteenth % 2 == 1) return;
    const int eighth = sixteenth / 2;
    const int note = kLead[bar][eighth];
    if (note > 0) {
        c.lead_step = phase_step(g_note_hz[note]);
        c.lead_on = true;
        c.lead_age = 0;
        c.lead_level = 1.f;
    } else if (note == 0) {
        c.lead_on = false;
    }
    const int bass = chord[0] - 12 + (eighth % 2 ? 12 : 0);
    c.bass_step = phase_step(g_note_hz[bass]);
    c.bass_amp = 0.20f;
    c.bass_gate = kChipStep * 2 * 8 / 10;
}

void chip_render(float* out, int frames, float gain) {
    Chiptune& c = g_chip;
    for (int i = 0; i < frames; ++i) {
        if (c.to_next == 0) {
            chip_step(c);
            c.to_next = kChipStep;
        }
        --c.to_next;
        if (c.lead_on) {
            c.lead_level = 0.6f + (c.lead_level - 0.6f) * g_lead_decay;
            ++c.lead_age;
        } else {
            c.lead_level *= g_lead_release;
        }
        c.lead_amp += (c.lead_level - c.lead_amp) * 0.02f;
        float vib = 0;
        if (c.lead_age > kRate / 4) {
            c.vib_phase += phase_step(5.5f);
            vib = 0.006f * sine(c.vib_phase);
        }
        c.lead_phase += (uint32_t)((float)c.lead_step * (1.f + vib));
        const float lead = c.lead_amp * 0.13f * (c.lead_phase < 0x40000000U ? 1.f : -1.f);
        c.arp_phase += c.arp_step;
        const float arp = c.arp_amp * (c.arp_phase < 0x20000000U ? 1.f : -1.f);
        c.arp_amp *= g_arp_decay;
        c.bass_phase += c.bass_step;
        const float tri = 2.f * fabsf((float)c.bass_phase * (2.f / 4294967296.f) - 1.f) - 1.f;
        if (c.bass_gate > 0) --c.bass_gate;
        else c.bass_amp *= 0.995f;
        const float bass = c.bass_amp * tri;
        c.kick_phase += phase_step(c.kick_hz);
        c.kick_hz = 45.f + (c.kick_hz - 45.f) * g_kick_sweep;
        const float kick = c.kick_amp * sine(c.kick_phase);
        c.kick_amp *= g_kick_decay;
        const float n = noise_bit(c) ? 1.f : -1.f;
        const float snare = c.snare_amp * n;
        c.snare_amp *= g_snare_decay;
        c.hat_low += (n - c.hat_low) * 0.3f;
        const float hat = c.hat_amp * (n - c.hat_low);
        c.hat_amp *= g_hat_decay;
        c.tone_low += (lead + arp - c.tone_low) * 0.55f;
        const float mid = c.tone_low + bass + kick + snare;
        out[2 * i] += gain * (mid - 0.15f * arp + 0.6f * hat);
        out[2 * i + 1] += gain * (mid + 0.15f * arp + 0.4f * hat);
    }
}

void init_decays() {
    g_bell_amp_decay = decay(1.1f);
    g_bell_index_decay = decay(0.12f);
    g_lead_decay = decay(0.15f);
    g_lead_release = decay(0.02f);
    g_arp_decay = decay(0.04f);
    g_kick_decay = decay(0.09f);
    g_kick_sweep = decay(0.03f);
    g_snare_decay = decay(0.06f);
    g_hat_decay = decay(0.012f);
    g_pad_lfo_step = phase_step(0.13f);
}

}

void music_reset(Track t) {
    if (t == Track::Mood && !mood_loaded()) t = Track::Fantasy;
    g_track = t;
    if (t == Track::Mood) mood_reset();
    if (t == Track::Ambient) ambient_reset();
    if (t == Track::Chiptune) chip_reset();
    song_reset(t);
}

void music_render(float* out, int frames, float gain) {
    switch (g_track) {
        case Track::Ambient: ambient_render(out, frames, gain); break;
        case Track::Chiptune: chip_render(out, frames, gain); break;
        case Track::Mood: mood_render(out, frames, gain); break;
        default: song_render(out, frames, gain); break;
    }
}

}
}
}
