/* Mutable Vibe -- Mutable Instruments Rings + Plaits as one instrument for the Akai MPC (Plugin SDK).
 *
 * Wraps two Mutable engines behind one `model` param: Rings (models 0-5) and a curated set of the
 * melodic Plaits engines (models 6-19; Elements, Noise and Grain are intentionally left out). Both DSP
 * cores are instantiated up front; `model` selects which one plays and renders. The host-independent C API
 * of rings_c.cpp / plaits_c.cpp (create/note_on/set_param/set_adsr/render) is used as is; this file adds the
 * filter + FX chain, the modulation system and, at the bottom, the mpc::Plugin adapter.
 *
 * Modulation: 4 free envelopes (ENV3-4 gated by their own ADSR, VEL1/VEL2 from note velocity), mod wheel,
 * aftertouch and 4 LFOs, each with a destination + bipolar amount, summed into a per-target offset applied
 * over the base params each render block (compute_mod()). All amounts default to 0.
 *
 * Contract: 44100 Hz, float stereo out, MIDI delivered sample-accurately by the adapter. Parameters reach the
 * engine through apply(state, key, value) (string keys, plain values).
 *
 * SPDX-License-Identifier: MIT */
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cmath>
#include <string>
#include <vector>
#include "mpc_plugin.h"

extern "C" {
void  *rings_create();
void   rings_free(void *h);
void   rings_note_on(void *h, int midi_note, float velocity);
void   rings_note_off(void *h, int midi_note);
void   rings_set_adsr(void *h, float attack_ms, float decay_ms, float sustain, float release_ms);
void   rings_set_param(void *h, int idx, float v);
void   rings_set_sample_rate(void *h, float sr);
void   rings_set_pitch_bend(void *h, int bend_14bit);
void   rings_set_mod_wheel(void *h, float v);
void   rings_set_aftertouch(void *h, float v);
void   rings_all_notes_off(void *h);
void   rings_render(void *h, float *out_L, float *out_R, int n_frames);

void  *plaits_create();
void   plaits_free(void *h);
void   plaits_note_on(void *h, int midi_note, float velocity);
void   plaits_note_off(void *h, int midi_note);
void   plaits_set_adsr(void *h, float attack_ms, float decay_ms, float sustain, float release_ms);
void   plaits_set_param(void *h, int idx, float v);
void   plaits_set_model(void *h, int ui_idx);
void   plaits_set_sample_rate(void *h, float sr);
void   plaits_set_pitch_bend(void *h, int bend_14bit);
void   plaits_set_mod_wheel(void *h, float v);
void   plaits_set_aftertouch(void *h, float v);
void   plaits_all_notes_off(void *h);
void   plaits_render(void *h, float *out_L, float *out_R, int n_frames);
void   plaits_set_filter_params(void *h, float base_hz, float env_amt, float res, float morph,
                                float key_track, float atk_ms, float dec_ms, float sus,
                                float rel_ms, int slope);
}

// The FX / filter cores are plain C; compile them into this translation unit (the SDK build only takes
// src/*.cpp). Their typed handles are used directly.
extern "C" {
#include "dsp/filter_c.c"   // C linkage: plaits_c.cpp calls the same filter
}
#include "dsp/reverb_c.c"
#include "dsp/delay_tape_c.c"
#include "dsp/chorus_c.c"
#include "dsp/sat_c.c"

/* Minimal linear ADSR, a drop-in for juce::ADSR (linear attack/decay/release). Used for ENV2 (filter env
 * on the Rings path) and ENV3-6 (free modulation envelopes). Times are ms. */
enum { ADSR_IDLE = 0, ADSR_ATK, ADSR_DEC, ADSR_SUS, ADSR_REL };
typedef struct {
    float sr;
    float atk_ms, dec_ms, rel_ms, sustain;
    float atk_inc, dec_inc, rel_inc;   /* per-sample level deltas */
    int   state;
    float level;
} adsr_t;

static void adsr_init(adsr_t *a, float sr) { a->sr = sr; a->state = ADSR_IDLE; a->level = 0.f;
    a->atk_ms = 10.f; a->dec_ms = 300.f; a->rel_ms = 500.f; a->sustain = 0.f; }
static void adsr_set(adsr_t *a, float atk_ms, float dec_ms, float sus, float rel_ms) {
    a->atk_ms = atk_ms > 0.1f ? atk_ms : 0.1f;
    a->dec_ms = dec_ms > 0.1f ? dec_ms : 0.1f;
    a->rel_ms = rel_ms > 0.1f ? rel_ms : 0.1f;
    a->sustain = sus < 0.f ? 0.f : (sus > 1.f ? 1.f : sus);
    a->atk_inc = 1000.f / (a->atk_ms * a->sr);
    a->dec_inc = (1.f - a->sustain) * 1000.f / (a->dec_ms * a->sr);
}
static void adsr_note_on(adsr_t *a)  { a->state = ADSR_ATK; }         /* retrigger from current level */
static void adsr_note_off(adsr_t *a) { if (a->state != ADSR_IDLE) {
    a->rel_inc = a->level * 1000.f / (a->rel_ms * a->sr); a->state = ADSR_REL; } }
static void adsr_reset(adsr_t *a)    { a->state = ADSR_IDLE; a->level = 0.f; }
static float adsr_process(adsr_t *a, int n) {
    for (int i = 0; i < n; i++) {
        switch (a->state) {
        case ADSR_ATK: a->level += a->atk_inc; if (a->level >= 1.f) { a->level = 1.f; a->state = ADSR_DEC; } break;
        case ADSR_DEC: a->level -= a->dec_inc; if (a->level <= a->sustain) { a->level = a->sustain; a->state = ADSR_SUS; } break;
        case ADSR_SUS: a->level = a->sustain; break;
        case ADSR_REL: a->level -= a->rel_inc; if (a->level <= 0.f) { a->level = 0.f; a->state = ADSR_IDLE; } break;
        default:       a->level = 0.f; break;
        }
    }
    return a->level;
}

/* ── Modulation target IDs (must match params.json <src>Target option order) ── */
enum {
    MOD_NONE = 0,
    MOD_STRUCTURE, MOD_BRIGHTNESS, MOD_DAMPING, MOD_POSITION, MOD_LPGDECAY,
    MOD_CUTOFF, MOD_RESONANCE, MOD_MORPH,
    MOD_REVDECAY, MOD_REVWET,
    MOD_DLYTIME, MOD_DLYFBK,
    MOD_COUNT
};

/* LFO waveform generator, ported from the Mac computeLFOValue (waves 0-4; 16-step dropped). */
static float lfo_wave_value(float phase, int waveform, float shape, float shValue) {
    const float TWO_PI = 6.28318530718f, HALF_PI = 1.57079632679f;
    switch (waveform) {
    case 0: { /* Sine + wavefold */
        float s = sinf(phase * TWO_PI);
        if (shape > 0.01f) s = sinf(s * (1.f + shape * 4.f) * HALF_PI);
        return s;
    }
    case 1: { /* Saw <-> Triangle <-> Reverse Saw */
        float peak = 1.f - shape; if (peak < 0.0001f) peak = 0.0001f; if (peak > 0.9999f) peak = 0.9999f;
        float s = phase < peak ? phase / peak : (1.f - phase) / (1.f - peak);
        return 2.f * s - 1.f;
    }
    case 2: { /* Triangle + linear wavefold on a skewed ramp */
        float peak = 0.5f - shape * 0.15f; if (peak < 0.35f) peak = 0.35f; if (peak > 0.5f) peak = 0.5f;
        float t = phase < peak ? phase / peak : (1.f - phase) / (1.f - peak);
        float s = 2.f * t - 1.f;
        if (shape > 0.01f) {
            float v = s * (1.f + shape * 6.f);
            float band = floorf((v + 1.f) * 0.25f);
            v = v - 4.f * band;
            if (v > 1.f) v = 2.f - v;
            int bandIdx = (int)fabsf(band);
            if (bandIdx == 2 || bandIdx == 4) {
                float v2 = v * 5.f;
                float band2 = floorf((v2 + 1.f) * 0.25f);
                v2 = v2 - 4.f * band2;
                if (v2 > 1.f) v2 = 2.f - v2;
                v = v2;
            }
            float decay = powf(0.75f, fabsf(band));
            s = -1.f + (v + 1.f) * decay;
        }
        return s;
    }
    case 3: /* Square + pulse width (5%-95%) */
        return phase < (0.05f + shape * 0.9f) ? 1.f : -1.f;
    case 4: /* S&H -- value set externally on phase wrap */
        return shValue;
    default: return 0.f;
    }
}

#define RINGS_MODELS 6
static const int kMelodicPlaits[14] = { 0, 1, 2, 3, 4, 5, 6, 7, 9, 10, 11, 12, 14, 15 };
#define PLAITS_MODELS ((int)(sizeof(kMelodicPlaits) / sizeof(kMelodicPlaits[0])))
#define NUM_MODELS    (RINGS_MODELS + PLAITS_MODELS)   /* 20 */

typedef struct {
    float atk, dec, sus, rel;   /* ms / 0..1 / ms */
    int   target;               /* MOD_* */
    float amount;               /* -1..1 */
    adsr_t env;
} modenv_t;

typedef struct {
    float rate;                 /* Hz (free-run) */
    int   wave;                 /* 0..4 */
    float shape;                /* 0..1 */
    int   target;               /* MOD_* */
    float amount;               /* -1..1 */
    int   bipolar;              /* 0 unipolar, 1 bipolar */
    int   sync;                 /* 0 free, 1 tempo-synced */
    int   div;                  /* division index into kDivBeats */
    float phase, shValue, shSmoothed, level;
} lfo_t;

/* Tempo-sync divisions (beats per cycle), matching params.json div options
 * ["1/16","1/8","1/4","1/2","1","2","4"]: a 1/4 note = 1 beat. */
/* LFO tempo-sync divisions: straight, up to long cycles (4 bars) -- long LFO cycles are musically useful. */
static const float kDivBeats[7] = { 0.25f, 0.5f, 1.f, 2.f, 4.f, 8.f, 16.f };
static const char *kDivLabels[7] = { "1/16", "1/8", "1/4", "1/2", "1/1", "2/1", "4/1" };
/* Delay tempo-sync divisions: includes two dotted values (1/8. , 1/4.) for classic dotted echoes; tops out
 * at 1/1 (very long delays are rarely wanted). Separate from the LFO set (see kDivBeats). */
static const float kDelayDivBeats[7] = { 0.25f, 0.5f, 0.75f, 1.f, 1.5f, 2.f, 4.f };
static const char *kDelayDivLabels[7] = { "1/16", "1/8", "1/8.", "1/4", "1/4.", "1/2", "1/1" };

typedef struct {
    void *rings;
    void *plaits;
    decltype(filter_create(0.f)) filter;      /* shared filter for the Rings path */
    decltype(reverb_create(0)) reverb;        /* FX chain */
    decltype(delay_create(0)) delay;
    decltype(chorus_create(0.f)) chorus;
    decltype(sat_create(0.f)) sat;
    float structure, brightness, damping, position;
    int   model;                              /* 0..NUM_MODELS-1 */
    float attack, decay, sustain, release;    /* attack/decay/release in ms, sustain 0..1 */
    float filterCutoff, filterResonance, filterMorph;   /* Hz, 0..1, 0..1 */
    int   filterSlope;                        /* 0=12 dB/oct  1=24 dB/oct */
    float reverbDecay, reverbDamping, reverbWet, reverbHipass;
    float delayTime, delayFeedback, delayTone, delayWet;   /* delayTime in ms */
    float chorusRate, chorusDepth, chorusWet;              /* chorusRate in Hz */
    float satDrive;
    /* ENV2 -> filter env */
    float filterEnvAmount;
    float env2Attack, env2Decay, env2Sustain, env2Release; /* ms / 0..1 / ms */
    adsr_t env2;                     /* port-side ENV2 for the Rings path (Plaits does its own per-voice) */
    float cutoffSmooth_;             /* one-pole smoother state for the Rings-path cutoff */
    int   noteCount_;                /* held-note count, gates the envelopes */
    /* Modulation */
    modenv_t menv[6];                /* [0,1]=ENV3/4 envs, [2,3]=Velocity slots, [4]=Mod Wheel, [5]=Aftertouch */
    lfo_t    lfo[4];                 /* LFO1-4 */
    int      modActive[MOD_COUNT];   /* per-target: a nonzero offset was pushed last block (so we restore base) */
    int      filterModWas;           /* filter cutoff/res/morph modulation was active last block */
    /* Global / performance */
    float    bpm;                    /* host tempo from the wrapper's "lfo_bpm" param (HAS_LFO_BPM) */
    int      octaveSemis;            /* octave transpose in semitones (octave * 12) */
    int      poly;                   /* Rings polyphony 1..4 (Plaits is fixed 4) */
    float    lpgDecay;               /* Plaits LPG decay 0..1 */
    int      delaySync;              /* 0 free, 1 tempo-synced */
    int      delayDiv;               /* division index into kDivBeats */
    float    delayTimeCur;           /* last delay time pushed (ms), so we only re-set on change */
    float    noteVel;                /* last note-on velocity 0..1, latched -- source for the velocity mod slots */
    float    modWheel;               /* CC1 0..1, latched -- source for the Mod Wheel mod slot (menv[4]) */
    float    aftertouch;             /* channel pressure 0..1, latched -- source for the Aftertouch slot (menv[5]) */
} state_t;

static int model_is_plaits(int model) { return model >= RINGS_MODELS; }

static float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }

static void push_adsr(state_t *s) {
    rings_set_adsr(s->rings, s->attack, s->decay, s->sustain, s->release);
    plaits_set_adsr(s->plaits, s->attack, s->decay, s->sustain, s->release);
}

/* push the filter settings to both paths (base values, no modulation) */
static void push_filter(state_t *s) {
    filter_set_cutoff(s->filter, s->filterCutoff);
    filter_set_resonance(s->filter, s->filterResonance);
    filter_set_morph(s->filter, 0.0f);   /* morph killed: filter is a clean resonant LP (see NOTES) */
    filter_set_slope(s->filter, s->filterSlope);
    plaits_set_filter_params(s->plaits, s->filterCutoff, s->filterEnvAmount, s->filterResonance,
                             0.0f, 0.0f,
                             s->env2Attack, s->env2Decay, s->env2Sustain, s->env2Release, s->filterSlope);
}

/* retrigger / release / reset the note-gated envelopes together */
static void envs_note_on(state_t *s)  { adsr_note_on(&s->env2);
    for (int i = 0; i < 4; i++) adsr_note_on(&s->menv[i].env); }
static void envs_note_off(state_t *s) { adsr_note_off(&s->env2);
    for (int i = 0; i < 4; i++) adsr_note_off(&s->menv[i].env); }
static void envs_reset(state_t *s)    { adsr_reset(&s->env2);
    for (int i = 0; i < 4; i++) adsr_reset(&s->menv[i].env); }

/* ── Delay safety / tone shaping (ported from the Vibe FX insert) ──────────────────────────────
 * The tape soft-clip in the feedback path (x*(1.5-0.5x^2)) has ~1.5x small-signal gain, so the real
 * loop gain is feedback*1.5. Cap the coefficient at 0.66 -> loop gain ~0.99 < 1: the delay still ALWAYS
 * decays when the input stops (very long near-self-oscillating tails at the top, but it can never feed
 * itself louder / run away). Paired with head_bump = 0 at create() (removes the 60 Hz feedback boost). */
static inline float delay_fb_curve(float f) {
    float c = f * 0.66f;
    return c < 0.f ? 0.f : (c > 0.66f ? 0.66f : c);
}
/* The one-pole feedback HP in the core is coef = 1 - v*0.98 (cutoff ~ linear in v), which bunches the
 * musical range into the first ~15% of a linear knob. Map u (0..1) to a LOG frequency (25 Hz .. 2500 Hz)
 * so each increment is a constant interval, then invert back to the core's v. */
static inline float hp_warp(float u) {
    if (u <= 0.001f) return 0.f;
    float fc = 25.f * powf(100.f, u);
    float v  = fc * 6.2831853f / (0.98f * 44100.f);
    return v < 0.f ? 0.f : (v > 1.f ? 1.f : v);
}
/* delayTone is one bipolar knob: 0.5 = neutral, left half a low-pass (dark), right half a feedback
 * high-pass (thins the runaway low end). Centre does nothing. */
static void apply_delay_tone(state_t *s) {
    float t = s->delayTone;
    if (t < 0.5f) { delay_set_tone(s->delay, t * 2.f); delay_set_hipass(s->delay, 0.f); }
    else          { delay_set_tone(s->delay, 1.f);     delay_set_hipass(s->delay, hp_warp((t - 0.5f) * 2.f)); }
}

/* apply one actual (un-normalised) value; the wrapper has already mapped 0..1 -> range for us */
static void apply(state_t *s, const char *key, double v) {
    if      (!strcmp(key, "structure"))  { s->structure  = (float)v; rings_set_param(s->rings, 0, s->structure);  plaits_set_param(s->plaits, 0, s->structure);  }
    else if (!strcmp(key, "brightness")) { s->brightness = (float)v; rings_set_param(s->rings, 1, s->brightness); plaits_set_param(s->plaits, 1, s->brightness); }
    else if (!strcmp(key, "damping"))    { s->damping    = (float)v; rings_set_param(s->rings, 2, s->damping);    plaits_set_param(s->plaits, 2, s->damping);    }
    else if (!strcmp(key, "position"))   { s->position   = (float)v; rings_set_param(s->rings, 3, s->position);   plaits_set_param(s->plaits, 3, s->position);   }
    else if (!strcmp(key, "model"))      {
        int m = (int)(v + 0.5); if (m < 0) m = 0; if (m > NUM_MODELS - 1) m = NUM_MODELS - 1;
        if (m != s->model) {                  /* switching model: silence both cores to avoid stuck notes */
            rings_all_notes_off(s->rings);
            plaits_all_notes_off(s->plaits);
            s->noteCount_ = 0;
            envs_reset(s);
        }
        s->model = m;
        if (model_is_plaits(m)) plaits_set_model(s->plaits, kMelodicPlaits[m - RINGS_MODELS]);
        else                    rings_set_param(s->rings, 4, (float)m);
    }
    else if (!strcmp(key, "attack"))     { s->attack  = (float)v; push_adsr(s); }
    else if (!strcmp(key, "decay"))      { s->decay   = (float)v; push_adsr(s); }
    else if (!strcmp(key, "sustain"))    { s->sustain = (float)v; push_adsr(s); }
    else if (!strcmp(key, "release"))    { s->release = (float)v; push_adsr(s); }
    else if (!strcmp(key, "filterCutoff"))    { s->filterCutoff    = (float)v; push_filter(s); }
    else if (!strcmp(key, "filterResonance")) { s->filterResonance = (float)v; push_filter(s); }
    else if (!strcmp(key, "filterMorph"))     { s->filterMorph     = (float)v; push_filter(s); }
    else if (!strcmp(key, "filterSlope"))     { int sl = (int)(v + 0.5); s->filterSlope = sl <= 0 ? 0 : 1; push_filter(s); }
    else if (!strcmp(key, "reverbDecay"))     { s->reverbDecay    = (float)v; reverb_set_decay(s->reverb, s->reverbDecay);     }
    else if (!strcmp(key, "reverbDamping"))   { s->reverbDamping  = (float)v; reverb_set_damping(s->reverb, s->reverbDamping); }
    else if (!strcmp(key, "reverbWet"))       { s->reverbWet      = (float)v; reverb_set_wet(s->reverb, s->reverbWet);         }
    else if (!strcmp(key, "reverbHipass"))    { s->reverbHipass   = (float)v; reverb_set_hipass(s->reverb, hp_warp(s->reverbHipass)); }
    else if (!strcmp(key, "delayTime"))       { s->delayTime      = (float)v; delay_set_time_ms(s->delay, s->delayTime);       }
    else if (!strcmp(key, "delayFeedback"))   { s->delayFeedback  = (float)v; delay_set_feedback(s->delay, delay_fb_curve(s->delayFeedback)); }
    else if (!strcmp(key, "delayTone"))       { s->delayTone      = (float)v; apply_delay_tone(s);                            }
    else if (!strcmp(key, "delayWet"))        { s->delayWet       = (float)v; /* send level applied in render */               }
    else if (!strcmp(key, "chorusRate"))      { s->chorusRate     = (float)v; chorus_set_rate(s->chorus, s->chorusRate);       }
    else if (!strcmp(key, "chorusDepth"))     { s->chorusDepth    = (float)v; chorus_set_depth(s->chorus, s->chorusDepth);     }
    else if (!strcmp(key, "chorusWet"))       { s->chorusWet      = (float)v; chorus_set_wet(s->chorus, s->chorusWet);         }
    else if (!strcmp(key, "satDrive"))        { s->satDrive       = (float)v; sat_set_amount(s->sat, s->satDrive);             }
    else if (!strcmp(key, "filterEnvAmount")) { s->filterEnvAmount = (float)v; push_filter(s); }
    else if (!strcmp(key, "env2Attack"))      { s->env2Attack  = (float)v; adsr_set(&s->env2, s->env2Attack, s->env2Decay, s->env2Sustain, s->env2Release); push_filter(s); }
    else if (!strcmp(key, "env2Decay"))       { s->env2Decay   = (float)v; adsr_set(&s->env2, s->env2Attack, s->env2Decay, s->env2Sustain, s->env2Release); push_filter(s); }
    else if (!strcmp(key, "env2Sustain"))     { s->env2Sustain = (float)v; adsr_set(&s->env2, s->env2Attack, s->env2Decay, s->env2Sustain, s->env2Release); push_filter(s); }
    else if (!strcmp(key, "env2Release"))     { s->env2Release = (float)v; adsr_set(&s->env2, s->env2Attack, s->env2Decay, s->env2Sustain, s->env2Release); push_filter(s); }
    else if (!strncmp(key, "env", 3) && key[3] >= '3' && key[3] <= '6') {
        int i = key[3] - '3';                 /* menv[0..3] = ENV3..ENV6 */
        modenv_t *m = &s->menv[i];
        const char *f = key + 4;
        if      (!strcmp(f, "Attack"))  { m->atk = (float)v; adsr_set(&m->env, m->atk, m->dec, m->sus, m->rel); }
        else if (!strcmp(f, "Decay"))   { m->dec = (float)v; adsr_set(&m->env, m->atk, m->dec, m->sus, m->rel); }
        else if (!strcmp(f, "Sustain")) { m->sus = (float)v; adsr_set(&m->env, m->atk, m->dec, m->sus, m->rel); }
        else if (!strcmp(f, "Release")) { m->rel = (float)v; adsr_set(&m->env, m->atk, m->dec, m->sus, m->rel); }
        else if (!strcmp(f, "Target"))  { int t = (int)(v + 0.5); m->target = (t < 0 ? 0 : (t >= MOD_COUNT ? MOD_COUNT - 1 : t)); }
        else if (!strcmp(f, "Amount"))  { m->amount = clampf((float)v, -1.f, 1.f); }
    }
    else if (!strncmp(key, "modwheel", 8) || !strncmp(key, "aftertouch", 10)) {
        modenv_t *m = &s->menv[key[0] == 'm' ? 4 : 5];   /* Mod Wheel -> menv[4], Aftertouch -> menv[5] */
        const char *f = key + (key[0] == 'm' ? 8 : 10);
        if      (!strcmp(f, "Target")) { int t = (int)(v + 0.5); m->target = (t < 0 ? 0 : (t >= MOD_COUNT ? MOD_COUNT - 1 : t)); }
        else if (!strcmp(f, "Amount")) { m->amount = clampf((float)v, -1.f, 1.f); }
    }
    else if (!strncmp(key, "lfo", 3) && key[3] >= '1' && key[3] <= '4') {
        int i = key[3] - '1';                 /* lfo[0..3] = LFO1..LFO4 */
        lfo_t *l = &s->lfo[i];
        const char *f = key + 4;
        if      (!strcmp(f, "Rate"))    { l->rate  = (float)v; }
        else if (!strcmp(f, "Wave"))    { int w = (int)(v + 0.5); l->wave = (w < 0 ? 0 : (w > 4 ? 4 : w)); }
        else if (!strcmp(f, "Shape"))   { l->shape = clampf((float)v, 0.f, 1.f); }
        else if (!strcmp(f, "Target"))  { int t = (int)(v + 0.5); l->target = (t < 0 ? 0 : (t >= MOD_COUNT ? MOD_COUNT - 1 : t)); }
        else if (!strcmp(f, "Amount"))  { l->amount = clampf((float)v, -1.f, 1.f); }
        else if (!strcmp(f, "Bipolar")) { l->bipolar = (v >= 0.5) ? 1 : 0; }
        else if (!strcmp(f, "Sync"))    { l->sync = (v >= 0.5) ? 1 : 0; }
        else if (!strcmp(f, "Div"))     { int d = (int)(v + 0.5); l->div = (d < 0 ? 0 : (d > 6 ? 6 : d)); }
    }
    else if (!strcmp(key, "lfo_bpm"))    { if (v > 1.0) s->bpm = (float)v; }   /* host tempo from the wrapper */
    else if (!strcmp(key, "lpgDecay"))   { s->lpgDecay = clampf((float)v, 0.f, 1.f); plaits_set_param(s->plaits, 4, s->lpgDecay); }
    else if (!strcmp(key, "polyphony"))  { int p = (int)(v + 0.5) + 1; s->poly = (p < 1 ? 1 : (p > 4 ? 4 : p)); rings_set_param(s->rings, 5, (float)s->poly); }   /* enum index 0..3 -> 1..4 voices */
    else if (!strcmp(key, "octave"))     {
        int oct = (int)lrint(v); if (oct < -2) oct = -2; if (oct > 2) oct = 2;
        int semis = oct * 12;
        if (semis != s->octaveSemis) {          /* transpose changed: silence to avoid stuck (mismatched) notes */
            rings_all_notes_off(s->rings); plaits_all_notes_off(s->plaits);
            s->noteCount_ = 0; envs_reset(s);
            s->octaveSemis = semis;
        }
    }
    else if (!strcmp(key, "delayDiv"))   { int d = (int)(v + 0.5); d = (d < 0 ? 0 : (d > 7 ? 7 : d));   /* 0 = free, 1..7 = divisions */
                                           s->delaySync = d > 0; if (d > 0) s->delayDiv = d - 1; }
}

static state_t *create() {
    state_t *s = (state_t *)calloc(1, sizeof(state_t));
    if (!s) return NULL;
    s->rings  = rings_create();
    s->plaits = plaits_create();
    s->filter = filter_create(44100.0f);
    s->reverb = reverb_create(44100);
    s->delay  = delay_create(44100);
    delay_set_head_bump(s->delay, 0.f);   /* safety: remove the 60 Hz feedback boost (bass runaway), see delay_fb_curve */
    s->chorus = chorus_create(44100.0f);
    s->sat    = sat_create(44100.0f);
    if (!s->rings || !s->plaits || !s->filter || !s->reverb || !s->delay || !s->chorus || !s->sat) {
        if (s->rings)  rings_free(s->rings);
        if (s->plaits) plaits_free(s->plaits);
        if (s->filter) filter_free(s->filter);
        if (s->reverb) reverb_free(s->reverb);
        if (s->delay)  delay_free(s->delay);
        if (s->chorus) chorus_free(s->chorus);
        if (s->sat)    sat_free(s->sat);
        free(s);
        return NULL;
    }
    rings_set_sample_rate(s->rings, 44100.0f);
    plaits_set_sample_rate(s->plaits, 44100.0f);
    adsr_init(&s->env2, 44100.0f);
    for (int i = 0; i < 6; i++) adsr_init(&s->menv[i].env, 44100.0f);
    for (int i = 0; i < 4; i++) {
        s->lfo[i].phase = 0.f; s->lfo[i].shValue = 0.f; s->lfo[i].shSmoothed = 0.f; s->lfo[i].level = 0.f;
    }
    s->noteCount_ = 0;
    /* reverb runs as a send: dry=0, no predelay/modulation for now (fixed neutral) */
    reverb_set_dry(s->reverb, 0.0f);
    reverb_set_modulate(s->reverb, 0.0f);
    reverb_set_predelay(s->reverb, 0.0f);
    /* defaults must match params.json so the first getParameter() matches each param's declared default */
    apply(s, "structure", 0.5);  apply(s, "brightness", 0.5);
    apply(s, "damping",   0.5);  apply(s, "position",   0.3);
    apply(s, "model", 1);   /* default model = R: SYMPATHETIC (plays on open) */
    apply(s, "attack", 2.0);  apply(s, "decay", 400.0);
    apply(s, "sustain", 0.8); apply(s, "release", 600.0);
    apply(s, "filterCutoff", 20000.0);  apply(s, "filterResonance", 0.0);
    apply(s, "filterMorph", 0.0);       apply(s, "filterSlope", 1);
    apply(s, "reverbDecay", 0.7);   apply(s, "reverbDamping", 0.0);  apply(s, "reverbWet", 0.0);
    apply(s, "reverbHipass", 0.0);
    apply(s, "delayTime", 300.0);   apply(s, "delayFeedback", 0.3);
    apply(s, "delayTone", 0.5);     apply(s, "delayWet", 0.0);
    apply(s, "chorusRate", 0.5);    apply(s, "chorusDepth", 0.3);    apply(s, "chorusWet", 0.0);
    apply(s, "satDrive", 0.0);
    apply(s, "filterEnvAmount", 0.0);
    apply(s, "env2Attack", 10.0);  apply(s, "env2Decay", 300.0);
    apply(s, "env2Sustain", 0.0);  apply(s, "env2Release", 500.0);
    /* ENV3-6 + LFO1-4: amounts default 0 (no modulation), so the raw synth is unchanged */
    for (int n = 3; n <= 6; n++) {
        char k[16];
        snprintf(k, sizeof k, "env%dAttack",  n); apply(s, k, 10.0);
        snprintf(k, sizeof k, "env%dDecay",   n); apply(s, k, 300.0);
        snprintf(k, sizeof k, "env%dSustain", n); apply(s, k, 0.0);
        snprintf(k, sizeof k, "env%dRelease", n); apply(s, k, 500.0);
        snprintf(k, sizeof k, "env%dTarget",  n); apply(s, k, 0.0);
        snprintf(k, sizeof k, "env%dAmount",  n); apply(s, k, 0.0);
    }
    for (int n = 1; n <= 4; n++) {
        char k[16];
        snprintf(k, sizeof k, "lfo%dRate",    n); apply(s, k, 1.0);
        snprintf(k, sizeof k, "lfo%dWave",    n); apply(s, k, 0.0);
        snprintf(k, sizeof k, "lfo%dShape",   n); apply(s, k, 0.0);
        snprintf(k, sizeof k, "lfo%dTarget",  n); apply(s, k, 0.0);
        snprintf(k, sizeof k, "lfo%dAmount",  n); apply(s, k, 0.0);
        snprintf(k, sizeof k, "lfo%dBipolar", n); apply(s, k, 0.0);
        snprintf(k, sizeof k, "lfo%dSync",    n); apply(s, k, 0.0);
        snprintf(k, sizeof k, "lfo%dDiv",     n); apply(s, k, 2.0);   /* 1/4 note */
    }
    /* Global / performance params */
    s->bpm = 120.f;
    apply(s, "lpgDecay", 1.0);   apply(s, "polyphony", 3.0);  apply(s, "octave", 0.0);   /* poly index 3 = 4 voices */
    apply(s, "delayDiv", 3.0);   /* default synced */
    s->cutoffSmooth_ = s->filterCutoff;
    s->delayTimeCur  = s->delayTime;
    return s;
}

static void destroy(state_t *s) {
    if (!s) return;
    rings_free(s->rings);
    plaits_free(s->plaits);
    filter_free(s->filter);
    reverb_free(s->reverb);
    delay_free(s->delay);
    chorus_free(s->chorus);
    sat_free(s->sat);
    free(s);
}

/* route note messages to the active core, control messages to both so they stay in sync on a switch */
static void midi(state_t *s, const uint8_t *msg, int len) {
    if (len < 2) return;
    int plaits = model_is_plaits(s->model);
    uint8_t st = msg[0] & 0xF0;
    int note = (int)msg[1] + s->octaveSemis;     /* octave transpose */
    if (note < 0) note = 0; else if (note > 127) note = 127;
    switch (st) {
    case 0x90:
        if (len >= 3 && msg[2] > 0) {
            s->noteVel = msg[2] / 127.0f;        /* latch velocity for the velocity mod slots (ENV5/6) */
            if (plaits) plaits_note_on(s->plaits, note, msg[2] / 127.0f);
            else        rings_note_on(s->rings, note, msg[2] / 127.0f);
            s->noteCount_++;
            envs_note_on(s);                     /* ENV2-6 retrigger on every note-on */
            s->cutoffSmooth_ = s->filterCutoff;  /* snap the Rings-path cutoff so the env sweep is clickless */
            filter_set_fc_smooth(s->filter, s->filterCutoff);
            break;
        }
        /* note-on with velocity 0 is a note-off */
        if (plaits) plaits_note_off(s->plaits, note); else rings_note_off(s->rings, note);
        if (--s->noteCount_ <= 0) { s->noteCount_ = 0; envs_note_off(s); }
        break;
    case 0x80:
        if (plaits) plaits_note_off(s->plaits, note); else rings_note_off(s->rings, note);
        if (--s->noteCount_ <= 0) { s->noteCount_ = 0; envs_note_off(s); }
        break;
    case 0xE0:
        if (len >= 3) {
            int bend = msg[1] | (msg[2] << 7);
            rings_set_pitch_bend(s->rings, bend);
            plaits_set_pitch_bend(s->plaits, bend);
        }
        break;
    case 0xB0:
        if (len >= 3) {
            if (msg[1] == 1)   { s->modWheel = msg[2] / 127.0f;                    /* latch for the Mod Wheel mod slot */
                                 rings_set_mod_wheel(s->rings, msg[2] / 127.0f); plaits_set_mod_wheel(s->plaits, msg[2] / 127.0f); }
            if (msg[1] >= 120) { rings_all_notes_off(s->rings); plaits_all_notes_off(s->plaits);
                                 s->noteCount_ = 0; envs_reset(s); }
        }
        break;
    case 0xD0:
        s->aftertouch = msg[1] / 127.0f;                     /* latch for the Aftertouch mod slot */
        rings_set_aftertouch(s->rings, msg[1] / 127.0f);
        plaits_set_aftertouch(s->plaits, msg[1] / 127.0f);
        break;
    default: break;
    }
}

/* Advance ENV3-6 + LFO1-4 by `frames` samples and sum their contributions per modulation target.
 * Returns via modVals[MOD_COUNT] (0 for untouched targets). */
static void compute_mod(state_t *s, int frames, float *modVals) {
    for (int i = 0; i < MOD_COUNT; i++) modVals[i] = 0.f;
    for (int i = 0; i < 6; i++) {
        modenv_t *m = &s->menv[i];
        /* menv[0..1] = ENV3/ENV4 free mod-envelopes (source = envelope level, gated by its own ADSR);
         * menv[2..3] = VELOCITY slots (latched note velocity, held on note-off);
         * menv[4] = MOD WHEEL, menv[5] = AFTERTOUCH (latched CC1 / channel pressure).
         * Same target/amount fields + path, so all stack with the LFO mods. */
        float src;
        if (i < 2) {
            src = adsr_process(&m->env, frames);             /* 0..1 envelope level */
            if (src <= 0.001f) continue;                     /* idle env: leave target at base */
        } else if (i < 4) {
            src = s->noteVel;                                /* latched velocity -- no snap-back */
            if (src <= 0.001f) continue;                     /* nothing played yet: leave target at base */
        } else {
            src = (i == 4) ? s->modWheel : s->aftertouch;    /* latched controller, 0 by default = no offset */
        }
        if (m->target > 0 && m->target < MOD_COUNT && fabsf(m->amount) > 0.001f)
            modVals[m->target] += m->amount * src;
    }
    for (int i = 0; i < 4; i++) {
        lfo_t *l = &s->lfo[i];
        float rate = l->sync ? (s->bpm / (60.f * kDivBeats[l->div])) : l->rate;   /* tempo-sync or free Hz */
        float inc = rate * (float)frames / 44100.0f;
        l->phase += inc;
        if (l->phase >= 1.f) {
            l->phase -= floorf(l->phase);
            if (l->wave == 4) l->shValue = (float)rand() / (float)RAND_MAX * 2.f - 1.f;  /* S&H */
        }
        float raw = lfo_wave_value(l->phase, l->wave, l->shape, l->shValue);
        if (l->wave == 4 && l->shape > 0.01f) {                                          /* S&H glide */
            float smoothHz = rate * (0.01f > (1.f - l->shape * 0.98f) ? 0.01f : (1.f - l->shape * 0.98f));
            float coeff = 1.f - expf(-6.28318530718f * smoothHz * (float)frames / 44100.0f);
            l->shSmoothed += (raw - l->shSmoothed) * clampf(coeff, 0.f, 1.f);
            raw = l->shSmoothed;
        }
        l->level = l->bipolar ? raw : (raw + 1.f) * 0.5f;
        if (l->target > 0 && l->target < MOD_COUNT && fabsf(l->amount) > 0.001f)
            modVals[l->target] += l->amount * l->level * (l->bipolar ? 0.5f : 1.0f);
    }
}

/* Clean below the knee (-2.5 dBFS), then a tanh knee up to full scale. A global tanh would colour even a
 * single voice; the knee keeps quiet material bit-exact and only rounds the peaks that polyphony stacks up.
 * Replaces the old hard clip so summed voices / FX overshoot saturate softly instead of tearing. */
static inline float master_clip(float x) {
    const float knee = 0.75f;
    float a = fabsf(x);
    if (a <= knee) return x;
    return copysignf(knee + (1.0f - knee) * tanhf((a - knee) / (1.0f - knee)), x);
}

/* Render `frames` samples of float stereo into outL/outR (overwritten). */
static void render(state_t *s, float *outL, float *outR, int frames) {
    int plaits = model_is_plaits(s->model);

    /* ── Modulation: advance sources once per block, apply offsets over the base params ── */
    float modVals[MOD_COUNT];
    compute_mod(s, frames, modVals);

    /* engine knobs (structure/brightness/damping/position): push base+mod, restore base when mod stops */
    const int engTgt[4] = { MOD_STRUCTURE, MOD_BRIGHTNESS, MOD_DAMPING, MOD_POSITION };
    const float engBase[4] = { s->structure, s->brightness, s->damping, s->position };
    for (int k = 0; k < 4; k++) {
        int t = engTgt[k];
        if (fabsf(modVals[t]) > 0.001f) {
            float val = clampf(engBase[k] + modVals[t], 0.f, 1.f);
            if (plaits) plaits_set_param(s->plaits, k, val); else rings_set_param(s->rings, k, val);
            s->modActive[t] = 1;
        } else if (s->modActive[t]) {
            if (plaits) plaits_set_param(s->plaits, k, engBase[k]); else rings_set_param(s->rings, k, engBase[k]);
            s->modActive[t] = 0;
        }
    }

    /* LPG decay (Plaits only): base+mod when active, restore base when it stops */
    if (fabsf(modVals[MOD_LPGDECAY]) > 0.001f) {
        if (plaits) plaits_set_param(s->plaits, 4, clampf(s->lpgDecay + modVals[MOD_LPGDECAY], 0.f, 1.f));
        s->modActive[MOD_LPGDECAY] = 1;
    } else if (s->modActive[MOD_LPGDECAY]) {
        plaits_set_param(s->plaits, 4, s->lpgDecay);
        s->modActive[MOD_LPGDECAY] = 0;
    }

    /* filter resonance/morph/cutoff modulation (cutoff handled per-chunk below for the Rings path) */
    float fres  = clampf(s->filterResonance + modVals[MOD_RESONANCE], 0.f, 1.f);
    float fmorph = 0.f;   /* morph killed: filter stays a clean resonant LP (MOD_MORPH is a dead target) */
    float cutoffMod = modVals[MOD_CUTOFF];
    int filterModNow = (fabsf(modVals[MOD_RESONANCE]) > 0.001f ||
                        fabsf(modVals[MOD_MORPH])     > 0.001f ||
                        fabsf(cutoffMod)              > 0.001f);
    if (filterModNow) {
        if (plaits) {
            float fc = s->filterCutoff;
            if (cutoffMod > 0.f) fc *= powf(20000.f / (fc > 1.f ? fc : 1.f),  cutoffMod);
            else if (cutoffMod < 0.f) fc *= powf(20.f / (fc > 1.f ? fc : 1.f), -cutoffMod);
            plaits_set_filter_params(s->plaits, clampf(fc, 20.f, 20000.f), s->filterEnvAmount, fres, fmorph,
                                     0.f, s->env2Attack, s->env2Decay, s->env2Sustain, s->env2Release, s->filterSlope);
        } else {
            filter_set_resonance(s->filter, fres);
            filter_set_morph(s->filter, fmorph);
        }
        s->filterModWas = 1;
    } else if (s->filterModWas) {
        push_filter(s);                 /* restore un-modulated filter params */
        s->filterModWas = 0;
    }

    /* reverb / delay modulation (base+mod when active, restore base when it stops) */
    if (fabsf(modVals[MOD_REVDECAY]) > 0.001f) { reverb_set_decay(s->reverb, clampf(s->reverbDecay + modVals[MOD_REVDECAY], 0.f, 1.f)); s->modActive[MOD_REVDECAY] = 1; }
    else if (s->modActive[MOD_REVDECAY]) { reverb_set_decay(s->reverb, s->reverbDecay); s->modActive[MOD_REVDECAY] = 0; }
    if (fabsf(modVals[MOD_REVWET]) > 0.001f) { reverb_set_wet(s->reverb, clampf(s->reverbWet + modVals[MOD_REVWET], 0.f, 1.f)); s->modActive[MOD_REVWET] = 1; }
    else if (s->modActive[MOD_REVWET]) { reverb_set_wet(s->reverb, s->reverbWet); s->modActive[MOD_REVWET] = 0; }
    /* Delay time: tempo-sync overrides modulation overrides the base time; only re-set on change. */
    float dlyTarget;
    if (s->delaySync) dlyTarget = clampf(kDelayDivBeats[s->delayDiv] * 60000.f / (s->bpm > 1.f ? s->bpm : 120.f), 10.f, 2000.f);
    else if (fabsf(modVals[MOD_DLYTIME]) > 0.001f) dlyTarget = clampf(s->delayTime + modVals[MOD_DLYTIME] * 2000.f, 10.f, 2000.f);
    else dlyTarget = s->delayTime;
    if (fabsf(dlyTarget - s->delayTimeCur) > 0.01f) { delay_set_time_ms(s->delay, dlyTarget); s->delayTimeCur = dlyTarget; }
    if (fabsf(modVals[MOD_DLYFBK]) > 0.001f) { delay_set_feedback(s->delay, delay_fb_curve(clampf(s->delayFeedback + modVals[MOD_DLYFBK], 0.f, 1.f))); s->modActive[MOD_DLYFBK] = 1; }
    else if (s->modActive[MOD_DLYFBK]) { delay_set_feedback(s->delay, delay_fb_curve(s->delayFeedback)); s->modActive[MOD_DLYFBK] = 0; }

    /* ── Render the active engine in <=128-frame chunks, run the FX chain ── */
    float L[128], R[128];
    float mix[256], rvb[256], snd[256], dly[256];   /* interleaved stereo, c <= 128 -> 256 floats */
    int done = 0;
    while (done < frames) {
        int c = frames - done;
        if (c > 128) c = 128;
        int n2 = c * 2;
        /* both rings_render() and plaits_render() accumulate (out += ...) and early-return on silence,
         * so start from zero each block */
        memset(L, 0, c * sizeof(float));
        memset(R, 0, c * sizeof(float));
        /* advance ENV2 for this chunk; drives the Rings-path filter env (Plaits runs its own per-voice) */
        float e2 = adsr_process(&s->env2, c);
        if (plaits) plaits_render(s->plaits, L, R, c);   /* Plaits filters per-voice internally */
        else        rings_render(s->rings, L, R, c);
        for (int i = 0; i < c; i++) { mix[i * 2] = L[i]; mix[i * 2 + 1] = R[i]; }

        /* Rings has no internal filter -> apply ENV2 + cutoff mod to the shared cutoff, then filter. */
        if (!plaits) {
            float fc = s->filterCutoff;
            if (s->filterEnvAmount > 0.001f && e2 > 0.001f) {
                float top = 20000.0f / (fc > 1.0f ? fc : 1.0f);
                fc *= powf(top, s->filterEnvAmount * e2);
            }
            if (cutoffMod > 0.f)      fc *= powf(20000.f / (fc > 1.f ? fc : 1.f),  cutoffMod);
            else if (cutoffMod < 0.f) fc *= powf(20.f    / (fc > 1.f ? fc : 1.f), -cutoffMod);
            if (fc < 20.0f) fc = 20.0f; else if (fc > 20000.0f) fc = 20000.0f;
            float tau = (fc >= s->cutoffSmooth_) ? 0.003f : 0.030f;
            float kS  = expf(-(float)c / (tau * 44100.0f));
            s->cutoffSmooth_ = kS * s->cutoffSmooth_ + (1.0f - kS) * fc;
            filter_set_cutoff(s->filter, s->cutoffSmooth_);
            filter_process(s->filter, mix, mix, c);
        }

        /* Insert effects first (saturation, then chorus), both in place: the sends below tap their output. */
        sat_process(s->sat, mix, c);
        chorus_process(s->chorus, mix, mix, c);

        /* Reverb send: dry=0 so reverb_process yields wet only, added back onto the dry mix */
        for (int i = 0; i < n2; i++) rvb[i] = mix[i];
        reverb_process(s->reverb, rvb, rvb, c);
        for (int i = 0; i < n2; i++) mix[i] += rvb[i];

        /* Delay send: input scaled by wet, delay output added back */
        for (int i = 0; i < n2; i++) snd[i] = mix[i] * s->delayWet;
        delay_process(s->delay, snd, dly, c);
        for (int i = 0; i < n2; i++) mix[i] += dly[i];

        for (int i = 0; i < c; i++) {
            float l = master_clip(mix[i * 2]);
            float r = master_clip(mix[i * 2 + 1]);
            /* flush denormals: the MPC host flushes them on 32-bit, but not on every CPU */
            outL[done + i] = fabsf(l) < 1e-20f ? 0.f : l;
            outR[done + i] = fabsf(r) < 1e-20f ? 0.f : r;
        }
        done += c;
    }
}


// ---------------------------------------------------------------------------------------------------
// MPC Plugin SDK adapter
// ---------------------------------------------------------------------------------------------------
namespace {

// Destinations as shown to the user (the engine's MORPH target is gone: the filter morph was retired).
const std::vector<std::string> kTargetNames = { "None", "Structure", "Brightness", "Damping", "Position", "LPG Decay",
                                                "Cutoff", "Resonance", "Rev Decay", "Rev Wet", "Dly Time", "Dly Fbk" };
const std::vector<std::string> kModelNames = { "R: Modal", "R: Sympathetic", "R: Inharm String", "R: FM Voice",
    "R: Quantized", "R: Reverb String", "P: VA VCF", "P: Phase Dist", "P: Wave Terrain", "P: String Machine",
    "P: Chiptune", "P: Virtual Analog", "P: Waveshaping", "P: FM", "P: Additive", "P: Wavetable", "P: Chord",
    "P: Swarm", "P: String", "P: Modal Synth" };
const std::vector<std::string> kDelayDivNames = { "Free", "1/16", "1/8", "1/8.", "1/4", "1/4.", "1/2", "1/1" };
const std::vector<std::string> kLfoDivNames   = { "1/16", "1/8", "1/4", "1/2", "1/1", "2/1", "4/1" };
const std::vector<std::string> kWaveNames     = { "Sine", "Saw-Tri", "Fold", "Square", "S&H" };

// One row per host parameter: how it is declared and how its value reaches apply().
struct Spec
{
    enum Kind { Float, Log, Choice, Int } kind;
    std::string id, name, key;      // id/name for the host, key for apply()
    float min, max, def;
    std::string unit;
    int decimals;
    float skew;                     // Float only (<1 = more resolution at the low end)
    float scale, offset;            // engine value = (plain + offset) * scale
    std::vector<std::string> choices;
    bool targetRemap;               // choice index -> engine MOD_* id (skips the retired MORPH slot)
};

} // namespace

class MutableVibe : public mpc::Plugin
{
public:
    static mpc::PluginInfo makeInfo()
    {
        mpc::PluginInfo i;
        i.name = "Mutable Vibe";
        i.vendor = "nachtaktiv303";
        i.uniqueId = MPC_FOURCC('M', 't', 'V', 'b');   // == "uid" in plugin.json
        i.version = 1100;
        i.isInstrument = true;
        i.numInputs = 0;
        i.numOutputs = 2;
        i.tailSamples = 0;
        return i;
    }

    MutableVibe() : mpc::Plugin(makeInfo())
    {
        using S = Spec;
        auto pct = [&](const char* id, const char* name, const char* key, float def, float lo = 0.f, float hi = 100.f) {
            specs_.push_back({S::Float, id, name, key, lo, hi, def, "%", 0, 1.f, 0.01f, 0.f, {}, false}); };
        auto ms = [&](const char* id, const char* name, const char* key, float lo, float hi, float def) {
            specs_.push_back({S::Float, id, name, key, lo, hi, def, "ms", 0, 0.5f, 1.f, 0.f, {}, false}); };
        auto choice = [&](const char* id, const char* name, const char* key, const std::vector<std::string>& c, int def, bool remap = false) {
            specs_.push_back({S::Choice, id, name, key, 0.f, 0.f, (float)def, "", 0, 1.f, 1.f, 0.f, c, remap}); };
        auto amount = [&](const char* id, const char* name, const char* key) { pct(id, name, key, 0.f, -100.f, 100.f); };

        // The first parameter gets nudged by the MPC on every prepare, so it must be harmless: a macro knob.
        pct("structure", "Structure/Harm", "structure", 50.f);
        pct("brightness", "Bright/Timbre", "brightness", 50.f);
        pct("damping", "Damping/Morph", "damping", 50.f);
        pct("position", "Position/Color", "position", 30.f);
        choice("model", "Model", "model", kModelNames, 1);
        pct("lpgDecay", "LPG Decay", "lpgDecay", 100.f);
        choice("polyphony", "Polyphony", "polyphony", {"1 Voice", "2 Voices", "3 Voices", "4 Voices"}, 3);
        specs_.push_back({S::Int, "octave", "Octave", "octave", -2.f, 2.f, 0.f, "", 0, 1.f, 1.f, 0.f, {}, false});
        ms("attack", "Attack", "attack", 0.f, 2000.f, 2.f);
        ms("decay", "Decay", "decay", 0.f, 2000.f, 400.f);
        pct("sustain", "Sustain", "sustain", 80.f);
        ms("release", "Release", "release", 0.f, 2000.f, 600.f);

        specs_.push_back({S::Log, "filterCutoff", "Cutoff", "filterCutoff", 20.f, 20000.f, 20000.f, "Hz", 0, 1.f, 1.f, 0.f, {}, false});
        pct("filterResonance", "Resonance", "filterResonance", 0.f);
        choice("filterSlope", "Slope", "filterSlope", {"12 dB", "24 dB"}, 1);
        pct("filterEnvAmount", "Filter Env", "filterEnvAmount", 0.f);
        ms("env2Attack", "Fenv Attack", "env2Attack", 1.f, 4000.f, 10.f);
        ms("env2Decay", "Fenv Decay", "env2Decay", 10.f, 3000.f, 300.f);
        pct("env2Sustain", "Fenv Sustain", "env2Sustain", 0.f);
        ms("env2Release", "Fenv Release", "env2Release", 50.f, 8000.f, 500.f);

        pct("reverbDecay", "Rev Decay", "reverbDecay", 70.f);
        pct("reverbDamping", "Rev Damping", "reverbDamping", 0.f);
        pct("reverbHipass", "Rev HiPass", "reverbHipass", 0.f);
        pct("reverbWet", "Reverb", "reverbWet", 0.f);
        choice("delayDiv", "Dly Div", "delayDiv", kDelayDivNames, 4);
        specs_.push_back({S::Log, "delayTime", "Dly Time", "delayTime", 10.f, 2000.f, 300.f, "ms", 0, 1.f, 1.f, 0.f, {}, false});
        pct("delayFeedback", "Dly Feedback", "delayFeedback", 30.f);
        specs_.push_back({S::Float, "delayTone", "Dly Tone", "delayTone", -100.f, 100.f, 0.f, "", 0, 1.f, 0.005f, 100.f, {}, false});
        pct("delayWet", "Delay", "delayWet", 0.f);
        specs_.push_back({S::Log, "chorusRate", "Chorus Rate", "chorusRate", 0.05f, 8.f, 0.5f, "Hz", 2, 1.f, 1.f, 0.f, {}, false});
        pct("chorusDepth", "Chorus Depth", "chorusDepth", 30.f);
        pct("chorusWet", "Chorus", "chorusWet", 0.f);
        pct("satDrive", "Drive", "satDrive", 0.f);

        for (int n = 3; n <= 4; ++n)
        {
            const std::string e = "env" + std::to_string(n), N = "Env" + std::to_string(n);
            ms((e + "Attack").c_str(),  (N + " Attack").c_str(),  (e + "Attack").c_str(),  1.f, 4000.f, 10.f);
            ms((e + "Decay").c_str(),   (N + " Decay").c_str(),   (e + "Decay").c_str(),   10.f, 3000.f, 300.f);
            pct((e + "Sustain").c_str(), (N + " Sustain").c_str(), (e + "Sustain").c_str(), 0.f);
            ms((e + "Release").c_str(), (N + " Release").c_str(), (e + "Release").c_str(), 50.f, 8000.f, 500.f);
            choice((e + "Target").c_str(), (N + " Dest").c_str(), (e + "Target").c_str(), kTargetNames, 0, true);
            amount((e + "Amount").c_str(), (N + " Amount").c_str(), (e + "Amount").c_str());
        }
        for (int n = 5; n <= 6; ++n)   // velocity slots (engine keys env5*/env6*)
        {
            const std::string e = "env" + std::to_string(n), N = "Vel" + std::to_string(n - 4);
            choice((e + "Target").c_str(), (N + " Dest").c_str(), (e + "Target").c_str(), kTargetNames, 0, true);
            amount((e + "Amount").c_str(), (N + " Amount").c_str(), (e + "Amount").c_str());
        }
        for (int n = 1; n <= 4; ++n)
        {
            const std::string l = "lfo" + std::to_string(n), N = "LFO" + std::to_string(n);
            specs_.push_back({S::Log, l + "Rate", N + " Rate", l + "Rate", 0.05f, 20.f, 1.f, "Hz", 2, 1.f, 1.f, 0.f, {}, false});
            choice((l + "Wave").c_str(), (N + " Wave").c_str(), (l + "Wave").c_str(), kWaveNames, 0);
            pct((l + "Shape").c_str(), (N + " Shape").c_str(), (l + "Shape").c_str(), 0.f);
            choice((l + "Target").c_str(), (N + " Dest").c_str(), (l + "Target").c_str(), kTargetNames, 0, true);
            amount((l + "Amount").c_str(), (N + " Amount").c_str(), (l + "Amount").c_str());
            choice((l + "Bipolar").c_str(), (N + " Polarity").c_str(), (l + "Bipolar").c_str(), {"Unipolar", "Bipolar"}, 0);
            choice((l + "Sync").c_str(), (N + " Sync").c_str(), (l + "Sync").c_str(), {"Free", "Sync"}, 0);
            choice((l + "Div").c_str(), (N + " Div").c_str(), (l + "Div").c_str(), kLfoDivNames, 2);
        }
        choice("modwheelTarget", "MW Dest", "modwheelTarget", kTargetNames, 0, true);
        amount("modwheelAmount", "MW Amount", "modwheelAmount");
        choice("aftertouchTarget", "AT Dest", "aftertouchTarget", kTargetNames, 0, true);
        amount("aftertouchAmount", "AT Amount", "aftertouchAmount");

        for (const Spec& sp : specs_)
        {
            switch (sp.kind)
            {
                case S::Float:  addParam(mpc::floatParam(sp.id.c_str(), sp.name.c_str(), sp.min, sp.max, sp.def, sp.unit.c_str(), sp.decimals, sp.skew)); break;
                case S::Log:    addParam(mpc::logParam(sp.id.c_str(), sp.name.c_str(), sp.min, sp.max, sp.def, sp.unit.c_str(), sp.decimals)); break;
                case S::Choice: addParam(mpc::choiceParam(sp.id.c_str(), sp.name.c_str(), sp.choices, (int)sp.def)); break;
                case S::Int:    addParam(mpc::intParam(sp.id.c_str(), sp.name.c_str(), (int)sp.min, (int)sp.max, (int)sp.def, sp.unit.c_str())); break;
            }
        }
        cache_.assign(specs_.size(), std::nanf(""));
    }

    ~MutableVibe() override { destroy(state_); state_ = nullptr; }

    void prepare(double /*sampleRate*/, int /*maxBlockSize*/) override
    {
        destroy(state_);                     // the DSP is fixed at 44.1 kHz, the MPC's only rate
        state_ = create();
        std::fill(cache_.begin(), cache_.end(), std::nanf(""));
        if (state_) pushParams(120.0);
    }

    void reset() override
    {
        if (!state_) return;                 // transport stop / resume: release everything that is sounding
        rings_all_notes_off(state_->rings);
        plaits_all_notes_off(state_->plaits);
        state_->noteCount_ = 0;
        envs_reset(state_);
    }

    void process(mpc::ProcessContext& ctx) override
    {
        float* outL = ctx.outputs[0];
        float* outR = ctx.numOutputs > 1 ? ctx.outputs[1] : ctx.outputs[0];
        if (!state_)
        {
            std::memset(outL, 0, sizeof(float) * (size_t)ctx.numFrames);
            if (outR != outL) std::memset(outR, 0, sizeof(float) * (size_t)ctx.numFrames);
            return;
        }
        pushParams(ctx.transport.bpm);

        // Render up to each MIDI event, apply it, continue: notes start on their exact sample.
        int pos = 0;
        for (int e = 0; e < ctx.numMidiEvents; ++e)
        {
            const mpc::MidiEvent& ev = ctx.midi[e];
            const int at = ev.sampleOffset < ctx.numFrames ? ev.sampleOffset : ctx.numFrames - 1;
            if (at > pos) { render(state_, outL + pos, outR + pos, at - pos); pos = at; }
            midi(state_, ev.data, ev.size);
        }
        if (pos < ctx.numFrames) render(state_, outL + pos, outR + pos, ctx.numFrames - pos);
        if (outR == outL) return;
        for (int i = 0; i < ctx.numFrames; ++i)       // never hand the host a NaN
        {
            if (!std::isfinite(outL[i])) outL[i] = 0.f;
            if (!std::isfinite(outR[i])) outR[i] = 0.f;
        }
    }

    // Value text for the delay time while synced is handled by the page (Time shows only while Dly Div is "Free").
private:
    void pushParams(double bpm)
    {
        const float b = bpm > 1.0 ? (float)bpm : 120.f;
        if (state_->bpm != b) state_->bpm = b;
        for (size_t i = 0; i < specs_.size(); ++i)
        {
            const float v = get((int)i);
            if (cache_[i] == v) continue;            // NaN never compares equal: the first call applies everything
            cache_[i] = v;
            const Spec& sp = specs_[i];
            double engine = ((double)v + sp.offset) * sp.scale;
            if (sp.targetRemap) engine = v >= 8.f ? v + 1.f : v;   // skip the retired MORPH destination
            apply(state_, sp.key.c_str(), engine);
        }
    }

    state_t* state_ = nullptr;
    std::vector<Spec> specs_;
    std::vector<float> cache_;
};

MPC_PLUGIN_ENTRY(MutableVibe)
