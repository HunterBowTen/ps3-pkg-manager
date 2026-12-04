#include <math.h>
#include <string.h>

#include <algorithm>
#include <string>
#include <vector>

#include "core/audio_synth.h"

namespace lib {
namespace audio {
namespace synth {

namespace {

constexpr float kToPhase = 683565275.6f;

inline uint32_t step_of(float hz) { return (uint32_t)(hz * (4294967296.0f / kRate)); }
inline float tri_wave(uint32_t p) { return 2.f * fabsf((float)p * (2.f / 4294967296.f) - 1.f) - 1.f; }
inline float saw(uint32_t p, uint32_t dp) {
    const float t = (float)p * (1.f / 4294967296.f), dt = (float)dp * (1.f / 4294967296.f);
    float x = 2.f * t - 1.f;
    if (t < dt) {
        const float u = t / dt;
        x -= u + u - u * u - 1.f;
    } else if (t > 1.f - dt) {
        const float u = (t - 1.f) / dt;
        x -= u * u + u + u + 1.f;
    }
    return x;
}
inline float lp(float hz) {
    const float x = 6.2831853f * hz / kRate;
    return x * (1.f - x * (0.5f - x * (1.f / 6.f)));
}
float fall(float seconds) { return (float)exp(-1.0 / (seconds * kRate)); }

enum Inst {
    PAD, SYNTHPAD, STRINGS, EPIANO, BELL, CELESTA, HARP, FLUTE, LEAD,
    SAWBASS, SUB, SQ50, SQ12, TRI,
    KICK, SNARE, HAT, SHAKER, CHIPHAT, CHIPSNARE, LOFIKICK, LOFISNARE,
    INSTS
};

struct InstDef {
    float attack, release;
    float rev, echo;
    float gain;
};
const InstDef kDefs[INSTS] = {
     {1.4f, 1.8f, 0.45f, 0.10f, 0.050f}, {0.03f, 0.35f, 0.35f, 0.05f, 0.045f},
     {0.9f, 1.2f, 0.55f, 0.0f, 0.040f}, {0.002f, 0.35f, 0.30f, 0.05f, 0.16f},
     {0.001f, 0.6f, 0.55f, 0.35f, 0.10f}, {0.001f, 0.5f, 0.45f, 0.15f, 0.13f},
     {0.0f, 0.3f, 0.35f, 0.05f, 0.30f}, {0.07f, 0.25f, 0.45f, 0.18f, 0.13f},
     {0.01f, 0.18f, 0.30f, 0.35f, 0.075f}, {0.003f, 0.06f, 0.05f, 0.0f, 0.16f},
     {0.02f, 0.4f, 0.0f, 0.0f, 0.22f}, {0.001f, 0.03f, 0.08f, 0.10f, 0.085f},
     {0.001f, 0.02f, 0.10f, 0.15f, 0.045f}, {0.001f, 0.02f, 0.0f, 0.0f, 0.22f},
     {0.0f, 0.05f, 0.05f, 0.0f, 0.38f}, {0.0f, 0.05f, 0.30f, 0.0f, 0.14f},
     {0.0f, 0.02f, 0.10f, 0.0f, 0.05f}, {0.0f, 0.02f, 0.10f, 0.0f, 0.03f},
     {0.0f, 0.01f, 0.0f, 0.0f, 0.05f}, {0.0f, 0.02f, 0.05f, 0.0f, 0.10f},
     {0.0f, 0.05f, 0.05f, 0.0f, 0.34f}, {0.0f, 0.05f, 0.25f, 0.0f, 0.10f},
};

struct Coefs {
    float attack_step[INSTS], release[INSTS];
    float ep_index, ep_tine, ep_body, bell_index, bell_body, cel_index, cel_body;
    float bass_sweep, kick_pitch, kick_body, lofikick_body, kick_click, snare_body, lofisnare_body, snare_tone;
    float hat, shaker, chiphat, chipsnare, sq12, sq_settle, duck, flute_breath;
    uint32_t vib_52, vib_55, vib_5, drift_07, drift_11;
    float c_pad, c_synthpad, c_strings, c_lead;
} g_c;

constexpr int kVoices = 40;
constexpr int kString = 2048;

struct Voice {
    bool on = false;
    Inst inst = PAD;
    float vel = 0, left = 0, right = 0;
    uint32_t inc = 0, p1 = 0, p2 = 0, p3 = 0, lfo = 0, lfo2 = 0;
    int age = 0, gate = 0;
    float env = 0, e1 = 0, e2 = 0, e3 = 0;
    float f1 = 0, f2 = 0, f3 = 0;
    float* ks = nullptr;
    int ks_len = 0, ks_at = 0;
    uint32_t seed = 1;
};

struct Line {
    std::vector<int> start, note, len;
    int total = 0;
};

Line parse(const std::vector<const char*>& bars) {
    Line line;
    for (const char* bar : bars) {
        const std::string b = bar;
        size_t i = 0;
        while (i < b.size()) {
            while (i < b.size() && b[i] == ' ') ++i;
            if (i >= b.size()) break;
            int n = -1;
            const char c = b[i++];
            if (c != 'r') {
                static const int kClass[7] = {9, 11, 0, 2, 4, 5, 7};
                int pc = kClass[c - 'a'];
                if (i < b.size() && b[i] == '#') {
                    ++pc;
                    ++i;
                } else if (i + 1 < b.size() && b[i] == 'b' && b[i + 1] >= '0' && b[i + 1] <= '9') {
                    --pc;
                    ++i;
                }
                int oct = 0;
                while (i < b.size() && b[i] >= '0' && b[i] <= '9') oct = oct * 10 + (b[i++] - '0');
                n = 12 * (oct + 1) + pc;
            }
            int l = 0;
            if (i < b.size() && b[i] == '/') {
                ++i;
                while (i < b.size() && b[i] >= '0' && b[i] <= '9') l = l * 10 + (b[i++] - '0');
            }
            if (n >= 0) {
                line.start.push_back(line.total);
                line.note.push_back(n);
                line.len.push_back(l);
            }
            line.total += l;
        }
    }
    return line;
}

class Engine;
struct Song {
    float bpm = 120, swing = 0.5f, level = 1.f, echo_beats = 0.75f;
    bool vinyl = false;
    virtual ~Song() {}
    virtual void step(Engine& e, int s) = 0;
};

class Engine {
public:
    void init() {
        for (Voice& v : voices_) v.ks = ks_store_ + (&v - voices_) * kString;
        static const int kCombs[4] = {1116, 1188, 1277, 1356}, kAllpasses[2] = {556, 441};
        float* at = rev_store_;
        for (int c = 0; c < 2; ++c) {
            for (int k = 0; k < 4; ++k) {
                comb_[c * 4 + k] = at;
                comb_len_[c * 4 + k] = (int)((kCombs[k] + 23 * c) * 1.088f);
                at += comb_len_[c * 4 + k];
            }
            for (int k = 0; k < 2; ++k) {
                ap_[c * 2 + k] = at;
                ap_len_[c * 2 + k] = (int)((kAllpasses[k] + 23 * c) * 1.088f);
                at += ap_len_[c * 2 + k];
            }
        }
    }

    void reset(Song* song) {
        song_ = song;
        for (Voice& v : voices_) v.on = false;
        memset(rev_store_, 0, sizeof rev_store_);
        memset(comb_at_, 0, sizeof comb_at_);
        memset(ap_at_, 0, sizeof ap_at_);
        memset(comb_keep_, 0, sizeof comb_keep_);
        memset(echo_l_, 0, sizeof echo_l_);
        memset(echo_r_, 0, sizeof echo_r_);
        echo_at_ = 0;
        echo_len_ = std::min(kEcho, (int)(song->echo_beats * 60.f / song->bpm * kRate));
        step_ = -1;
        to_next_ = 0;
        duck_ = 0;
        crackle_ = 0;
        rng_ = 12345;
    }

    void note(Inst inst, int midi, float len16, float vel, float pan = 0) {
        if (midi < 0 || midi > 127) return;
        Voice* v = nullptr;
        for (Voice& x : voices_)
            if (!x.on) {
                v = &x;
                break;
            }
        if (!v) {
            v = &voices_[0];
            for (Voice& x : voices_)
                if (x.env * x.vel < v->env * v->vel) v = &x;
        }
        float* ks = v->ks;
        *v = Voice();
        v->ks = ks;
        v->on = true;
        v->inst = inst;
        v->vel = vel;
        v->left = 0.5f - 0.5f * pan;
        v->right = 0.5f + 0.5f * pan;
        v->inc = step_of(g_note_hz[midi]);
        v->gate = (int)(len16 * 60.f / song_->bpm / 4.f * kRate);
        v->e1 = v->e2 = v->e3 = 1.f;
        rng_ = rng_ * 1664525u + 1013904223u;
        v->seed = hash(rng_) | 1;
        if (inst == HARP) {
            v->ks_len = std::max(2, std::min(kString, (int)(kRate / g_note_hz[midi])));
            uint32_t r = v->seed;
            float soft = 0;
            for (int i = 0; i < v->ks_len; ++i) {
                r = hash(r + 1);
                soft += ((float)(int32_t)r * (1.f / 2147483648.f) - soft) * 0.5f;
                v->ks[i] = soft;
            }
        }
        if (inst == KICK) v->f1 = 110.f;
        if (inst == KICK || inst == LOFIKICK) duck_ = 1.f;
    }

    void render(float* out, int frames, float gain) {
        const float g = gain * 2.f * song_->level;
        for (int i = 0; i < frames; ++i) {
            if (to_next_ <= 0) {
                ++step_;
                song_->step(*this, step_);
                const float pair = 2.f * 60.f / song_->bpm / 4.f * kRate;
                to_next_ += (step_ % 2 == 0 ? song_->swing : 1.f - song_->swing) * pair;
            }
            to_next_ -= 1.f;
            duck_ *= g_c.duck;
            const float duck = 1.f - 0.55f * duck_;
            float l = 0, r = 0, rev = 0, echo = 0;
            for (Voice& v : voices_) {
                if (!v.on) continue;
                float s;
                if (!voice(v, duck, s)) {
                    v.on = false;
                    continue;
                }
                const InstDef& d = kDefs[v.inst];
                l += s * v.left;
                r += s * v.right;
                rev += s * d.rev;
                echo += s * d.echo;
            }
            const float el = echo_l_[echo_at_], er = echo_r_[echo_at_];
            echo_l_[echo_at_] = echo + er * 0.35f;
            echo_r_[echo_at_] = el * 0.35f;
            if (++echo_at_ >= echo_len_) echo_at_ = 0;
            l += 0.6f * el;
            r += 0.6f * er;
            rev += 0.3f * (el + er);
            l += reverb(rev, 0);
            r += reverb(rev, 1);
            if (song_->vinyl) {
                rng_ = rng_ * 1664525u + 1013904223u;
                const float n = (float)(int32_t)rng_ * (1.f / 2147483648.f);
                if ((rng_ >> 8) % 6000 == 0) crackle_ = n > 0 ? 0.06f : -0.06f;
                const float c = crackle_ + 0.003f * n;
                crackle_ *= 0.6f;
                l += c;
                r += c;
            }
            out[2 * i] += g * l;
            out[2 * i + 1] += g * r;
        }
    }

private:
    bool voice(Voice& v, float duck, float& out) {
        if (v.age < v.gate) v.env = std::min(1.f, v.env + g_c.attack_step[v.inst]);
        else {
            v.env *= g_c.release[v.inst];
            if (v.env < 0.0005f) return false;
        }
        float s = 0;
        switch (v.inst) {
            case PAD:
            case SYNTHPAD: {
                const uint32_t i1 = (uint32_t)((float)v.inc * 0.9962f), i2 = (uint32_t)((float)v.inc * 1.0038f);
                v.p1 += i1;
                v.p2 += i2;
                const float x = saw(v.p1, i1) + saw(v.p2, i2);
                const float c = v.inst == PAD ? g_c.c_pad : g_c.c_synthpad;
                v.f1 += (x - v.f1) * c;
                v.f2 += (v.f1 - v.f2) * c;
                s = v.inst == SYNTHPAD ? v.f2 * duck : v.f2;
                break;
            }
            case STRINGS: {
                v.lfo += g_c.drift_07;
                v.lfo2 += g_c.drift_11;
                const uint32_t i1 = (uint32_t)((float)v.inc * (0.995f + 0.002f * sine(v.lfo)));
                const uint32_t i2 = (uint32_t)((float)v.inc * 1.004f);
                const uint32_t i3 = (uint32_t)((float)v.inc * (1.f + 0.003f * sine(v.lfo2)));
                v.p1 += i1;
                v.p2 += i2;
                v.p3 += i3;
                const float x = saw(v.p1, i1) + saw(v.p2, i2) + saw(v.p3, i3);
                v.f1 += (x - v.f1) * g_c.c_strings;
                v.f2 += (v.f1 - v.f2) * g_c.c_strings;
                v.f3 += (v.f2 - v.f3) * g_c.c_strings;
                s = v.f3;
                break;
            }
            case EPIANO: {
                v.p1 += v.inc;
                v.p3 += v.inc * 14;
                const float index = 1.3f * v.e1 + 0.25f, tine = 0.35f * v.e2 * sine(v.p3);
                s = sine(v.p1 + (uint32_t)(int32_t)((index * sine(v.p1) + tine) * kToPhase)) * v.e3;
                v.e1 *= g_c.ep_index;
                v.e2 *= g_c.ep_tine;
                v.e3 *= g_c.ep_body;
                break;
            }
            case BELL:
            case CELESTA: {
                const bool bell = v.inst == BELL;
                v.p1 += v.inc;
                v.p2 += (uint32_t)((float)v.inc * (bell ? 3.5f : 4.f));
                const float index = (bell ? 1.8f : 1.2f) * v.e1;
                s = sine(v.p1 + (uint32_t)(int32_t)(index * sine(v.p2) * kToPhase)) * v.e3;
                v.e1 *= bell ? g_c.bell_index : g_c.cel_index;
                v.e3 *= bell ? g_c.bell_body : g_c.cel_body;
                break;
            }
            case HARP: {
                const int next = v.ks_at + 1 == v.ks_len ? 0 : v.ks_at + 1;
                const float y = v.ks[v.ks_at];
                v.ks[v.ks_at] = 0.4985f * (y + v.ks[next]);
                v.ks_at = next;
                s = y;
                break;
            }
            case FLUTE: {
                float vib = 1.f;
                if (v.age > kRate * 35 / 100) {
                    v.lfo += g_c.vib_5;
                    v.f3 = std::min(1.f, v.f3 + 3.f / kRate);
                    vib += 0.006f * v.f3 * sine(v.lfo);
                }
                v.p1 += (uint32_t)((float)v.inc * vib);
                v.seed = hash(v.seed + 0x9E3779B9u);
                v.f1 += ((float)(int32_t)v.seed * (1.f / 2147483648.f) - v.f1) * g_c.flute_breath;
                s = sine(v.p1) + 0.18f * sine(v.p1 * 2) + 0.06f * sine(v.p1 * 3) + 0.35f * v.f1;
                break;
            }
            case LEAD: {
                float vib = 1.f;
                if (v.age > kRate * 3 / 10) {
                    v.lfo += g_c.vib_52;
                    vib += 0.005f * sine(v.lfo);
                }
                const uint32_t i1 = (uint32_t)((float)v.inc * vib), i2 = (uint32_t)((float)v.inc * vib * 1.004f);
                v.p1 += i1;
                v.p2 += i2;
                const float x = saw(v.p1, i1) + 0.6f * saw(v.p2, i2);
                v.f1 += (x - v.f1) * g_c.c_lead;
                v.f2 += (v.f1 - v.f2) * g_c.c_lead;
                s = v.f2;
                break;
            }
            case SAWBASS: {
                v.p1 += v.inc;
                v.p2 += v.inc / 2;
                const float x = saw(v.p1, v.inc) + 0.5f * (v.p2 < 0x80000000u ? 1.f : -1.f);
                const float c = lp(250.f + 2200.f * v.e1);
                v.e1 *= g_c.bass_sweep;
                v.f1 += (x - v.f1) * c;
                v.f2 += (v.f1 - v.f2) * c;
                s = v.f2;
                break;
            }
            case SUB:
                v.p1 += v.inc;
                s = sine(v.p1);
                break;
            case SQ50:
            case SQ12: {
                float vib = 1.f;
                if (v.age > kRate / 4) {
                    v.lfo += g_c.vib_55;
                    vib += 0.006f * sine(v.lfo);
                }
                v.p1 += (uint32_t)((float)v.inc * vib);
                const float x = v.p1 < (v.inst == SQ50 ? 0x80000000u : 0x20000000u) ? 1.f : -1.f;
                v.f1 += (x - v.f1) * 0.5f;
                if (v.inst == SQ12) {
                    s = v.f1 * v.e1;
                    v.e1 *= g_c.sq12;
                } else {
                    s = v.f1 * (0.65f + 0.35f * v.e1);
                    v.e1 *= g_c.sq_settle;
                }
                break;
            }
            case TRI:
                v.p1 += v.inc;
                s = tri_wave(v.p1);
                break;
            case KICK:
            case LOFIKICK: {
                const float hz = 45.f + (v.inst == KICK ? v.f1 : 110.f * v.e1);
                v.p1 += step_of(hz);
                s = sine(v.p1) * v.e3;
                if (v.inst == KICK) {
                    v.f1 *= g_c.kick_pitch;
                    v.seed = hash(v.seed + 0x9E3779B9u);
                    s += 0.15f * (float)(int32_t)v.seed * (1.f / 2147483648.f) * v.e2;
                    v.e2 *= g_c.kick_click;
                    v.e3 *= g_c.kick_body;
                } else {
                    v.e1 *= g_c.kick_pitch;
                    v.e3 *= g_c.lofikick_body;
                }
                if (v.age > kRate * 6 / 10) return false;
                break;
            }
            case SNARE:
            case LOFISNARE: {
                v.seed = hash(v.seed + 0x9E3779B9u);
                const float n = (float)(int32_t)v.seed * (1.f / 2147483648.f);
                v.f1 += (n - v.f1) * (v.inst == SNARE ? 0.6f : 0.25f);
                v.p1 += step_of(190.f);
                s = v.f1 * v.e3 + 0.5f * sine(v.p1) * v.e2;
                v.e3 *= v.inst == SNARE ? g_c.snare_body : g_c.lofisnare_body;
                v.e2 *= g_c.snare_tone;
                if (v.age > kRate * 7 / 10) return false;
                break;
            }
            case HAT:
            case SHAKER:
            case CHIPHAT: {
                v.seed = hash(v.seed + 0x9E3779B9u);
                const float n = v.inst == CHIPHAT ? ((v.seed & 1) ? 1.f : -1.f) : (float)(int32_t)v.seed * (1.f / 2147483648.f);
                v.f1 += (n - v.f1) * 0.35f;
                s = (n - v.f1) * v.e3;
                v.e3 *= v.inst == HAT ? g_c.hat : v.inst == SHAKER ? g_c.shaker : g_c.chiphat;
                if (v.age > kRate * 3 / 10) return false;
                break;
            }
            case CHIPSNARE: {
                v.seed = hash(v.seed + 0x9E3779B9u);
                s = ((v.seed & 1) ? 1.f : -1.f) * v.e3;
                v.e3 *= g_c.chipsnare;
                if (v.age > kRate * 4 / 10) return false;
                break;
            }
            default:
                break;
        }
        ++v.age;
        out = s * v.env * v.vel * kDefs[v.inst].gain;
        return true;
    }

    float reverb(float in, int c) {
        float out = 0;
        for (int k = c * 4; k < c * 4 + 4; ++k) {
            float* b = comb_[k];
            const float y = b[comb_at_[k]];
            comb_keep_[k] = y * 0.7f + comb_keep_[k] * 0.3f;
            b[comb_at_[k]] = in + comb_keep_[k] * 0.86f;
            if (++comb_at_[k] == comb_len_[k]) comb_at_[k] = 0;
            out += y;
        }
        for (int k = c * 2; k < c * 2 + 2; ++k) {
            float* b = ap_[k];
            const float y = b[ap_at_[k]];
            b[ap_at_[k]] = out + y * 0.5f;
            out = y - out;
            if (++ap_at_[k] == ap_len_[k]) ap_at_[k] = 0;
        }
        return out * 0.25f;
    }

    static constexpr int kEcho = 40000;
    Song* song_ = nullptr;
    Voice voices_[kVoices];
    float ks_store_[kVoices * kString];
    float rev_store_[14000];
    float* comb_[8];
    float* ap_[4];
    int comb_len_[8], ap_len_[4], comb_at_[8], ap_at_[4];
    float comb_keep_[8];
    float echo_l_[kEcho], echo_r_[kEcho];
    int echo_at_ = 0, echo_len_ = 1;
    int step_ = -1;
    float to_next_ = 0, duck_ = 0, crackle_ = 0;
    uint32_t rng_ = 12345;
};

inline void play_line(Engine& e, const Line& line, int s, Inst inst, float vel, float pan = 0, int transpose = 0) {
    if (line.total == 0) return;
    const int at = s % line.total;
    for (size_t k = 0; k < line.start.size(); ++k)
        if (line.start[k] == at) e.note(inst, line.note[k] + transpose, (float)line.len[k], vel, pan);
}

struct Fantasy : Song {
    const int root[16] = {40, 36, 43, 38, 40, 36, 45, 47, 36, 38, 47, 40, 45, 38, 43, 47};
    const int third[16] = {3, 4, 4, 4, 3, 4, 3, 4, 4, 4, 3, 3, 3, 4, 4, 4};
    const int seventh[16] = {0, 0, 0, 0, 0, 0, 0, 10, 0, 0, 0, 0, 0, 0, 0, 10};
    Line melody;
    Fantasy() {
        bpm = 76;
        level = 0.56f;
        melody = parse({"g5/6 f#5/2 e5/4 b4/4", "c5/6 d5/2 e5/8", "a5/6 g5/2 e5/4 c5/4", "d#5/8 f#5/4 b5/4",
                        "c6/6 b5/2 g5/4 e5/4", "f#5/6 g5/2 a5/8", "b5/4 a5/4 f#5/4 d5/4", "e5/12 r/4",
                        "c6/6 b5/2 a5/4 e5/4", "f#5/6 e5/2 d5/4 a5/4", "b5/6 a5/2 g5/4 d5/4", "f#5/8 d#5/4 b4/4"});
    }
    void step(Engine& e, int s) override {
        const int bar = (s / 16) % 16, in = s % 16, round = s / 256;
        const int r = root[bar], t3 = third[bar];
        if (in % 2 == 0) {
            const int up[8] = {0, 7, 12, 12 + t3, 19, 12 + t3, 12, 7};
            e.note(HARP, r + up[in / 2], 4, in == 0 ? 1.f : 0.7f, -0.25f);
        }
        if (in == 0) {
            e.note(STRINGS, r + 12, 16, 1.f, -0.3f);
            e.note(STRINGS, r + 12 + t3, 16, 1.f, 0.1f);
            e.note(STRINGS, seventh[bar] ? r + 12 + seventh[bar] : r + 19, 16, 1.f, 0.4f);
            e.note(SUB, r < 43 ? r : r - 12, 16, 0.55f);
        }
        if (bar >= 4) play_line(e, melody, (bar - 4) * 16 + in, FLUTE, 1.f, 0.15f, round % 2 && bar < 10 ? -12 : 0);
        if (in == 0 && bar % 4 == 0 && s > 0) e.note(BELL, r + 36 + (bar % 8 ? 7 : 0), 8, 0.5f, 0.4f);
    }
};

struct Crystal : Song {
    const int pad[4][4] = {{50, 57, 61, 66}, {55, 59, 62, 66}, {50, 54, 57, 62}, {52, 57, 59, 61}};
    const int sub[4] = {38, 43, 35, 33};
    const int arp[4][5] = {{74, 78, 81, 85, 88}, {79, 83, 86, 90, 81}, {74, 78, 81, 83, 86}, {76, 81, 83, 85, 88}};
    Crystal() {
        bpm = 66;
        level = 0.60f;
    }
    void step(Engine& e, int s) override {
        const int chord = (s / 32) % 4, in = s % 32, round = s / 128;
        if (in == 0) {
            for (int k = 0; k < 4; ++k) e.note(PAD, pad[chord][k], 34, 1.f, k % 2 ? 0.4f : -0.4f);
            e.note(SUB, sub[chord], 32, 0.8f);
        }
        if (s < 16 || in % 2) return;
        static const int kOrder[8] = {0, 1, 2, 3, 4, 3, 2, 1};
        const uint32_t h = hash((uint32_t)s * 2654435761u + (uint32_t)(round % 4) * 977u);
        if ((h % 100) < (in % 8 == 0 ? 95u : 55u))
            e.note(BELL, arp[chord][kOrder[(in / 2) % 8]], 6, 0.45f + 0.35f * ((h >> 8) & 255) / 255.f,
                   ((int)((h >> 16) & 255) - 128) / 200.f);
    }
};

struct MusicBox : Song {
    const int root[16] = {43, 40, 36, 38, 43, 40, 45, 38, 43, 40, 36, 38, 43, 40, 38, 43};
    const int upper[16][2] = {{59, 62}, {55, 59}, {55, 64}, {54, 60}, {59, 62}, {55, 59}, {57, 60}, {54, 57},
                              {59, 62}, {55, 59}, {55, 64}, {54, 60}, {59, 62}, {55, 59}, {54, 60}, {59, 62}};
    Line melody;
    MusicBox() {
        bpm = 84;
        level = 0.99f;
        melody = parse({"d5/4 g5/4 b5/4", "b5/6 a5/2 g5/4", "e5/4 g5/4 c6/4", "c6/6 b5/2 a5/4",
                        "b5/4 d6/4 b5/4", "g5/6 a5/2 b5/4", "c6/4 b5/4 a5/4", "a5/12",
                        "d6/4 b5/4 g5/4", "e6/6 d6/2 b5/4", "c6/4 e6/4 g5/4", "f#5/6 a5/2 c6/4",
                        "b5/4 a5/4 g5/4", "e5/4 g5/4 b5/4", "a5/4 c6/4 f#5/4", "g5/12"});
    }
    void step(Engine& e, int s) override {
        const int bar = (s / 12) % 16, in = s % 12;
        if (in == 0) e.note(HARP, root[bar], 12, 1.f, -0.2f);
        if (in == 4 || in == 8)
            for (int k = 0; k < 2; ++k) e.note(HARP, upper[bar][k], 4, 0.6f, 0.2f);
        if (s >= 48) play_line(e, melody, (s - 48) % (16 * 12), CELESTA, 0.9f, 0.1f);
    }
};

struct Lofi : Song {
    const int keys[4][4] = {{57, 60, 64, 67}, {55, 59, 62, 64}, {53, 57, 60, 64}, {52, 55, 59, 62}};
    const int bass[4] = {41, 40, 38, 36};
    Line melody;
    Lofi() {
        bpm = 78;
        swing = 0.58f;
        vinyl = true;
        level = 0.75f;
        melody = parse({"r/4 e5/2 g5/2 a5/6 g5/2", "r/2 b4/2 d5/4 e5/8", "r/4 f5/2 e5/2 d5/4 c5/4", "e5/4 d5/4 b4/8"});
    }
    void step(Engine& e, int s) override {
        const int bar = (s / 16) % 8, in = s % 16, chord = bar % 4;
        if (in == 0 || in == 7 || (in == 10 && bar % 2 == 1))
            for (int k = 0; k < 4; ++k)
                e.note(EPIANO, keys[chord][k], in == 0 ? 6.f : 2.f, in == 0 ? 0.8f : 0.55f, (k - 1.5f) * 0.25f);
        if (in == 0) e.note(SUB, bass[chord], 5, 1.f);
        if (in == 8) e.note(SUB, bass[chord], 3, 0.8f);
        if (in == 14) e.note(SUB, bass[chord] + 7, 2, 0.7f);
        if (in == 0 || in == 7 || in == 10) e.note(LOFIKICK, 36, 1, in == 0 ? 1.f : 0.7f);
        if (in == 4 || in == 12) e.note(LOFISNARE, 60, 1, 1.f);
        if (in % 2 == 0) e.note(SHAKER, 90, 1, in % 4 == 2 ? 0.9f : 0.5f, -0.3f);
        if (bar >= 4) play_line(e, melody, (bar - 4) * 16 + in, BELL, 0.55f, 0.2f);
    }
};

struct NightDrive : Song {
    const int pad[4][3] = {{57, 62, 65}, {58, 62, 65}, {57, 60, 65}, {55, 60, 64}};
    const int bass[4] = {38, 34, 41, 36};
    Line lead_a, lead_b;
    NightDrive() {
        bpm = 96;
        level = 0.84f;
        lead_a = parse({"a4/4 d5/4 f5/6 e5/2", "d5/8 r/4 c5/2 d5/2", "c5/4 f5/4 a5/6 g5/2", "g5/8 e5/4 c5/4",
                        "a4/4 d5/4 f5/6 g5/2", "a5/6 g5/2 f5/4 d5/4", "c5/4 f5/4 e5/4 c5/4", "e5/12 r/4"});
        lead_b = parse({"d6/8 c6/4 a5/4", "bb5/8 a5/4 f5/4", "a5/6 g5/2 f5/4 c5/4", "e5/8 g5/8"});
    }
    void step(Engine& e, int s) override {
        const int bar = (s / 16) % 16, in = s % 16, chord = bar % 4;
        if (in == 0)
            for (int k = 0; k < 3; ++k) e.note(SYNTHPAD, pad[chord][k], 16, 1.f, (k - 1) * 0.5f);
        if (in % 2 == 0) e.note(SAWBASS, bass[chord] + (in == 14 ? 12 : 0), 1.6f, in % 4 == 0 ? 1.f : 0.8f);
        if (in % 4 == 0) e.note(KICK, 36, 1, 1.f);
        if (in == 4 || in == 12) e.note(SNARE, 60, 1, 1.f);
        if (in % 2 == 0) e.note(HAT, 90, 1, in % 4 == 2 ? 1.f : 0.5f, 0.3f);
        if (bar >= 4 && bar < 12) play_line(e, lead_a, (bar - 4) * 16 + in, LEAD, 1.f);
        if (bar >= 12) play_line(e, lead_b, (bar - 12) * 16 + in, LEAD, 1.f);
    }
};

struct PixelQuest : Song {
    const int chords[16][3] = {{60, 64, 67}, {55, 59, 62}, {57, 60, 64}, {53, 57, 60}, {60, 64, 67}, {55, 59, 62},
                               {57, 60, 64}, {53, 57, 60}, {53, 57, 60}, {55, 59, 62}, {52, 55, 59}, {57, 60, 64},
                               {53, 57, 60}, {55, 59, 62}, {60, 64, 67}, {60, 64, 67}};
    Line lead;
    PixelQuest() {
        bpm = 132;
        level = 0.89f;
        lead = parse({"e5/2 g5/2 c6/4 b5/2 g5/2 e5/4", "d5/2 g5/2 b5/4 a5/2 g5/2 d5/4", "c5/2 e5/2 a5/4 g5/2 e5/2 c5/4",
                      "f5/4 a5/4 g5/4 f5/2 e5/2", "e5/2 g5/2 c6/4 d6/2 c6/2 b5/4", "b5/4 d6/4 g5/8",
                      "a5/2 b5/2 c6/4 b5/2 a5/2 e5/4", "f5/2 g5/2 a5/2 c6/2 a5/8", "c6/6 a5/2 f5/8", "d6/6 b5/2 g5/8",
                      "e6/4 d6/4 b5/4 g5/4", "a5/12 c6/4", "c6/4 a5/4 f5/4 a5/4", "b5/4 d6/4 g6/8",
                      "e6/4 d6/4 c6/4 g5/4", "c6/12 r/4"});
    }
    void step(Engine& e, int s) override {
        const int bar = (s / 16) % 16, in = s % 16;
        const int* c = chords[bar];
        play_line(e, lead, bar * 16 + in, SQ50, 1.f);
        static const int kOrder[4] = {0, 1, 2, 1};
        if (s >= 16 * 16 || bar >= 8) e.note(SQ12, c[kOrder[in % 4]] + 12, 1, 1.f, 0.3f);
        if (in % 2 == 0) e.note(TRI, c[0] - 12 + ((in / 2) % 2 ? 12 : 0), 1.6f, 1.f);
        if (in == 0 || in == 8 || (in == 6 && bar % 2)) e.note(KICK, 36, 1, 0.9f);
        if (in == 4 || in == 12) e.note(CHIPSNARE, 60, 1, 1.f);
        if (in % 4 == 2) e.note(CHIPHAT, 90, 1, 1.f, -0.3f);
    }
};

Engine g_engine;
Fantasy g_fantasy;
Crystal g_crystal;
MusicBox g_music_box;
Lofi g_lofi;
NightDrive g_night_drive;
PixelQuest g_pixel_quest;
Song* g_song = nullptr;

}

void songs_init() {
    for (int i = 0; i < INSTS; ++i) {
        g_c.attack_step[i] = kDefs[i].attack > 0 ? 1.f / (kDefs[i].attack * kRate) : 1.f;
        g_c.release[i] = fall(std::max(0.005f, kDefs[i].release * 0.35f));
    }
    g_c.ep_index = fall(0.35f);
    g_c.ep_tine = fall(0.02f);
    g_c.ep_body = fall(1.6f);
    g_c.bell_index = fall(0.18f);
    g_c.bell_body = fall(1.4f);
    g_c.cel_index = fall(0.08f);
    g_c.cel_body = fall(0.9f);
    g_c.bass_sweep = fall(0.10f);
    g_c.kick_pitch = fall(0.03f);
    g_c.kick_body = fall(0.16f);
    g_c.lofikick_body = fall(0.12f);
    g_c.kick_click = fall(0.004f);
    g_c.snare_body = fall(0.12f);
    g_c.lofisnare_body = fall(0.09f);
    g_c.snare_tone = fall(0.04f);
    g_c.hat = fall(0.035f);
    g_c.shaker = fall(0.05f);
    g_c.chiphat = fall(0.015f);
    g_c.chipsnare = fall(0.07f);
    g_c.sq12 = fall(0.06f);
    g_c.sq_settle = fall(0.08f);
    g_c.duck = fall(0.12f);
    g_c.flute_breath = 0.08f;
    g_c.vib_52 = step_of(5.2f);
    g_c.vib_55 = step_of(5.5f);
    g_c.vib_5 = step_of(5.f);
    g_c.drift_07 = step_of(0.7f / 6.2831853f);
    g_c.drift_11 = step_of(1.1f / 6.2831853f);
    g_c.c_pad = lp(1000.f);
    g_c.c_synthpad = lp(2400.f);
    g_c.c_strings = lp(1500.f);
    g_c.c_lead = lp(3200.f);
    g_engine.init();
}

bool song_reset(Track t) {
    switch (t) {
        case Track::Fantasy: g_song = &g_fantasy; break;
        case Track::Crystal: g_song = &g_crystal; break;
        case Track::MusicBox: g_song = &g_music_box; break;
        case Track::Lofi: g_song = &g_lofi; break;
        case Track::NightDrive: g_song = &g_night_drive; break;
        case Track::PixelQuest: g_song = &g_pixel_quest; break;
        default: g_song = nullptr; return false;
    }
    g_engine.reset(g_song);
    return true;
}

void song_render(float* out, int frames, float gain) {
    if (g_song) g_engine.render(out, frames, gain);
}

}
}
}
