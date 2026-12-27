/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 SPLNTR (splntrAVdesigns) */
/* splfm-core: see splfm_core.h. Line for line, the voice follows public/lab/splfm-processor.js (the copy under
 * tests/core/ref/ is the one it is tested against); the comments name the JS where the port is not obvious. */
#include "splfm_core.h"

#ifdef SPLFM_REF                         /* the reference build: double state, libm (tests only) */
#include <math.h>
#define R_SIN(x) sin(x)
#define R_TAN(x) tan(x)
#define R_EXP(x) exp(x)
#define R_EXP2(x) pow(2.0, (x))
#define R_FLOOR(x) floor(x)
#define R_TANH(x) tanh(x)
#define R_PI 3.14159265358979323846
#else                                    /* the device build: float, fm1-base's fastmath (no libm) */
#include "fastmath.h"
#define R_SIN(x) fm_sinf(x)
#define R_TAN(x) fm_tanf(x)
#define R_EXP(x) fm_expf(x)
#define R_EXP2(x) fm_exp2f(x)
#define R_FLOOR(x) fm_floorf(x)
#define R_TANH(x) fm_tanhf(x)
#define R_PI 3.14159265358979f
#endif
typedef splfm_real real;
/* K(0.5): a constant in the state's precision (a bare 0.5 is a double: on the FM-1's float-only FPU, software maths) */
#ifdef SPLFM_REF
#define K(x) x
#else
#define K(x) x##f
#endif

/* the phases: the JS's [0, 1) doubles in the reference build; 32-bit fractions on the device */
#ifdef SPLFM_REF
typedef double pinc_t;
#define PH(x) (x)                                       /* as cycles */
#define PINC(inc) (inc)
static int ph_step(double *ph, double inc) { *ph += inc; if (*ph >= 1) { *ph -= 1; return 1; } return 0; }
#else
typedef uint32_t pinc_t;
#define PH(x) ((float)(x) * 2.3283064e-10f)            /* 2^-32 */
static uint32_t PINC(float inc)                          /* cycles a sample, its fraction in 32 bits */
{
    inc -= fm_floorf(inc);
    if (!(inc < 1.0f))                                   /* (-1e-9 - floor rounds to 1.0) */
        inc = 0.0f;
    /* by way of int32 (a float to uint32 conversion needs a runtime call on some FPUs); the upper half less 0.5,
     * which is exact there (a small inc less 0.5 would lose its low bits: ~1e-6 of a note's pitch) */
    if (inc < 0.5f)
        return (uint32_t)(int32_t)(inc * 4294967296.0f);
    return (uint32_t)(int32_t)((inc - 0.5f) * 4294967296.0f) + 0x80000000u;
}
static int ph_step(uint32_t *ph, uint32_t inc) { uint32_t o = *ph; *ph = o + inc; return *ph < o; }
#endif

#define SIZE SPLFM_WT_SIZE
#define FRAMES SPLFM_WT_FRAMES
#define STRIDE (SIZE + 1u)               /* a frame and its guard sample */
static const uint32_t MIPS[SPLFM_WT_MIPS] = {48, 12, 3};
static const float RATIOS[10] = {0.5f, 1, 1.5f, 2, 3, 4, 5, 6, 7, 8};
static const float DELAY_TIMES[4] = {0.125f, 0.25f, 0.375f, 0.5f};
static const float FEEDBACKS[4] = {0.2f, 0.35f, 0.5f, 0.7f};

#ifdef SPLFM_WT_FLOAT
#define WT_SCALE 1.0f
#else
#define WT_SCALE (1.0f / 32767.0f)
#endif
#define DL_SCALE 8192.0f                 /* the delay line's int16: 1.0 is 8192, so 4x headroom */

/* never let a non-finite value into the state: exponent all ones (NaN, +-inf), checked on the bits */
static int bad(real x)
{
    union { float f; uint32_t u; } b;
    b.f = (float)x;
    return (b.u & 0x7F800000u) == 0x7F800000u;
}

/* a decaying value (an envelope's tail, a filter's state with no input) heads for the denormals, which cost ~100x a
 * normal operation on x86 and in WebAssembly, and on the FM-1's FPU nobody has measured: it goes to 0 below 1e-20,
 * ~400 dB under the signal */
#define FLUSH(x) do { if ((x) < K(1e-20) && (x) > -K(1e-20)) (x) = 0; } while (0)

static int32_t iround(float v) { return (int32_t)(v < 0.0f ? v - 0.5f : v + 0.5f); }   /* JS Math.round, near enough for 0..9 */
static float clampf(float x, float lo, float hi) { return x < lo ? lo : x > hi ? hi : x; }

/* ------------------------------------------------------------------ tables --- */
/* buildTables(): 32 frames, sine -> triangle -> saw, additive, peak-normalised, in MIPS harmonic counts. Integer
 * harmonics of a SIZE-sample cycle land on table indices, so one sine table serves them all. */
void splfm_tables(splfm_wt_t *wt, float *scratch)
{
    float *sn = scratch, *tab = scratch + SIZE;
    uint32_t i, m, f, h;
    for (i = 0; i < SIZE; i++)
        sn[i] = (float)R_SIN(K(2.0) * R_PI * (real)i / (real)SIZE);
    for (m = 0; m < SPLFM_WT_MIPS; m++) {
        uint32_t H = MIPS[m];
        for (f = 0; f < FRAMES; f++) {
            real mm = (real)f / (real)(FRAMES - 1u);
            real t = mm < K(0.5) ? mm * 2 : (mm - K(0.5)) * 2;
            float coef[49];
            real peak = 0, norm;
            splfm_wt_t *out = wt + (m * FRAMES + f) * STRIDE;
            for (h = 1; h <= H; h++) {
                real sine = h == 1u ? 1 : 0;
                real tri = (h & 1u) ? ((((h - 1u) / 2u) & 1u) ? -1 : 1) * (8 / (R_PI * R_PI * (real)(h * h))) : 0;
                real saw = ((h & 1u) ? 1 : -1) * (2 / (R_PI * (real)h));
                coef[h] = (float)(mm < K(0.5) ? sine * (1 - t) + tri * t : tri * (1 - t) + saw * t);
            }
            for (i = 0; i < SIZE; i++) {
                real s = 0;
                for (h = 1; h <= H; h++)
                    if (coef[h] != 0.0f)
                        s += (real)coef[h] * (real)sn[(i * h) % SIZE];
                tab[i] = (float)s;
                if ((s < 0 ? -s : s) > peak)
                    peak = s < 0 ? -s : s;
            }
            norm = peak > 0 ? 1 / peak : 1;
            for (i = 0; i < SIZE; i++) {
#ifdef SPLFM_WT_FLOAT
                out[i] = (float)((real)tab[i] * norm);
#else
                out[i] = (int16_t)iround((float)((real)tab[i] * norm) * 32767.0f);
#endif
            }
            out[SIZE] = out[0];          /* the guard sample, for interpolation */
        }
    }
}

/* -------------------------------------------------------------- parameters --- */
/* params.ts PARAMS: id, min, max, def, step */
const splfm_param_t SPLFM_PARAMS[SPLFM_NPARAM] = {
    {"wtPos", 0, 1, 0.49f, 0},        {"semi", -12, 12, 0, 1},       {"fine", -100, 100, 0, 1},
    {"level", 0, 1, 0.8f, 0},         {"octave", -2, 2, -1, 1},      {"retrig", 0, 1, 1, 1},
    {"ratio", 0, 9, 3, 1},            {"fmAmount", 0, 1, 0.35f, 0},  {"fmFeedback", 0, 1, 0.12f, 0},
    {"opEnv", 0, 1, 0.6f, 0},         {"attack", 0.001f, 2, 0.005f, 0}, {"decay", 0.01f, 4, 0.8f, 0},
    {"sustain", 0, 1, 0.45f, 0},      {"release", 0.005f, 4, 0.22f, 0}, {"lfoRate", 0.05f, 20, 2, 0},
    {"lfoAmount", 0, 1, 0.2f, 0},     {"lfoDest", 0, 3, 0, 1},       {"lfoShape", 0, 3, 0, 1},
    {"cutoff", 40, 18000, 4200, 0},   {"res", 0, 1, 0.2f, 0},        {"drive", 0, 1, 0.2f, 0},
    {"mix", 0, 1, 0.25f, 0},          {"delayTime", 0, 3, 2, 1},     {"feedback", 0, 3, 1, 1},
};

/* the fx targets from the fx parameters (engine.ts set()) */
static void fx_targets(splfm_t *s, float *drive, float *dry, float *wet, float *fb, float *dt)
{
    float d = s->p[SPLFM_DRIVE], mx = s->p[SPLFM_MIX];
    *drive = 1.0f / (1.0f + d * 0.9f);
    *dry = 1.0f - mx * 0.35f;
    *wet = mx * 0.9f;
    *fb = FEEDBACKS[iround(clampf(s->p[SPLFM_FEEDBACK], 0, 3))];
    *dt = DELAY_TIMES[iround(clampf(s->p[SPLFM_DELAY_TIME], 0, 3))] * s->sr;
}

static void drive_curve(splfm_t *s)      /* driveCurve(): tanh(k x) / tanh(k), k = 1 + 24 drive, as a table */
{
    float k = 1.0f + s->p[SPLFM_DRIVE] * 24.0f;
    uint32_t i;
    s->drive_k = k;
    s->drive_norm = (float)(1 / R_TANH((real)k));
    for (i = 0; i <= SPLFM_DRIVE_N; i++) {
        float x = (float)i * (2.0f / (float)SPLFM_DRIVE_N) - 1.0f;
        s->drive_lut[i] = (float)R_TANH((real)(k * x)) * s->drive_norm;
    }
}

void splfm_set(splfm_t *s, uint32_t id, float v)
{
    const splfm_param_t *d;
    if (id >= SPLFM_NPARAM || bad(v))
        return;
    d = &SPLFM_PARAMS[id];
    s->p[id] = clampf(v, d->min, d->max);
    if (id == SPLFM_DRIVE)
        drive_curve(s);
}

void splfm_patch(splfm_t *s, const float v[SPLFM_NPARAM])
{
    uint32_t i;
    for (i = 0; i < SPLFM_NPARAM; i++)
        splfm_set(s, i, v[i]);
}

static void smooth_snap(splfm_t *s)      /* the smoothed copies = the parameters, at once */
{
    s->s_wt = s->p[SPLFM_WT_POS];
    s->s_fine = s->p[SPLFM_FINE];
    s->s_level = s->p[SPLFM_LEVEL];
    s->s_fm = s->p[SPLFM_FM_AMOUNT];
    s->s_fb = s->p[SPLFM_FM_FEEDBACK];
    s->s_openv = s->p[SPLFM_OP_ENV];
    s->s_lfoamt = s->p[SPLFM_LFO_AMOUNT];
    s->s_cutoff = s->p[SPLFM_CUTOFF];
    s->s_res = s->p[SPLFM_RES];
}

void splfm_init(splfm_t *s, float sr, const splfm_wt_t *wt, int16_t *dl, int16_t *dr)
{
    uint32_t i;
    float drive, dry, wet, fb, dt;
    {                                    /* zero the whole state (no memset: no libc in the core) */
        unsigned char *b = (unsigned char *)s;
        for (i = 0; i < sizeof *s; i++)
            b[i] = 0;
    }
    s->sr = sr;
    s->wt = wt;
    for (i = 0; i < SPLFM_NPARAM; i++)
        s->p[i] = SPLFM_PARAMS[i].def;
    smooth_snap(s);
    s->note = 60;
    s->vel = 1;
    s->freq = 261.6f;
    s->rng = 0x2545F491u;
    s->dl = dl;
    s->dr = dr;
    s->dlen = SPLFM_DELAY_LEN(sr);
    for (i = 0; i < s->dlen; i++)
        dl[i] = dr[i] = 0;
    drive_curve(s);
    fx_targets(s, &drive, &dry, &wet, &fb, &dt);
    s->g_drive = drive;
    s->g_dry = dry;
    s->g_wet = wet;
    s->g_fb = fb;
    s->d_time = dt;
    s->out_gain = 0.9f;
    s->lim_g = 1.0f;
}

/* ------------------------------------------------------------------- notes --- */
static void trigger(splfm_t *s, int32_t n, float vel, int retrigger)
{
    s->note = n;
    s->vel = vel;
    if (retrigger) {
        s->stage = 1;                    /* attack rises from the current level: no click */
        s->mod_env = 1;
        if (s->env < K(0.0001)) {
            s->phase = 0;
            s->mod_phase = 0;
        }
    }
}

static void held_remove(splfm_t *s, int32_t n)
{
    uint32_t i, j;
    for (i = 0; i < s->nheld; i++)
        if (s->held[i] == n) {
            for (j = i + 1u; j < s->nheld; j++)
                s->held[j - 1u] = s->held[j];
            s->nheld--;
            return;
        }
}

void splfm_note_on(splfm_t *s, int32_t note, float vel)
{
    held_remove(s, note);
    if (s->nheld == SPLFM_MAX_HELD)      /* full: the oldest goes */
        held_remove(s, s->held[0]);
    s->held[s->nheld++] = note;
    vel = bad(vel) ? 1.0f : clampf(vel, 0, 1);
    trigger(s, note, vel, s->stage == 0 || s->stage == 3 || s->p[SPLFM_RETRIG] >= 0.5f);
}

void splfm_note_off(splfm_t *s, int32_t note)
{
    held_remove(s, note);
    if (s->nheld == 0) {
        if (s->stage != 0)
            s->stage = 3;
    } else if (note == s->note) {
        trigger(s, s->held[s->nheld - 1u], s->vel, 0);   /* back to the note held before: legato */
    }
}

void splfm_all_off(splfm_t *s)
{
    s->nheld = 0;
    if (s->stage != 0)
        s->stage = 3;
}

void splfm_bend(splfm_t *s, float st) { s->bend = bad(st) ? 0.0f : st; }

/* ------------------------------------------------------------------- voice --- */
static float rnd(splfm_t *s)             /* Math.random(): [0, 1), from xorshift32 */
{
    uint32_t x = s->rng;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    s->rng = x;
    return (float)(x >> 8) * (1.0f / 16777216.0f);
}

static real lfo(splfm_t *s, int32_t shape)
{
    real ph = PH(s->lfo_phase);
    switch (shape) {
    case 1: return ph < K(0.5) ? ph * 4 - 1 : 3 - ph * 4;
    case 2: return ph < K(0.5) ? 1 : -1;
    case 3: return s->sh;
    default: return R_SIN(2 * R_PI * ph);
    }
}

#define SMOOTH(a, t) do { real d_ = (real)(t) - (a); (a) = (d_ < 0 ? -d_ : d_) < K(1e-9) ? (real)(t) : (a) + d_ * K(0.35); } while (0)
void splfm_voice_begin(splfm_t *s)       /* process(): the smoothers, once a 128-frame block */
{
    SMOOTH(s->s_wt, s->p[SPLFM_WT_POS]);
    SMOOTH(s->s_fine, s->p[SPLFM_FINE]);
    SMOOTH(s->s_level, s->p[SPLFM_LEVEL]);
    SMOOTH(s->s_fm, s->p[SPLFM_FM_AMOUNT]);
    SMOOTH(s->s_fb, s->p[SPLFM_FM_FEEDBACK]);
    SMOOTH(s->s_openv, s->p[SPLFM_OP_ENV]);
    SMOOTH(s->s_lfoamt, s->p[SPLFM_LFO_AMOUNT]);
    SMOOTH(s->s_cutoff, s->p[SPLFM_CUTOFF]);
    SMOOTH(s->s_res, s->p[SPLFM_RES]);
}

static real maxr(real a, real b) { return a > b ? a : b; }

void splfm_voice_render(splfm_t *s, float *out, uint32_t n)   /* render(): one span */
{
    const real sr = s->sr;
    const float *p = s->p;
    uint32_t i;
    int32_t dest, shape, ri, mip, fi;
    real ratio, attack_inc, decay_coef, rel_coef, mod_decay_coef, lfo_now, semis, target, f;
    pinc_t inc, mod_inc, lfo_inc;
    real fc, g, k, a1, a2, a3, wt, ff, index, fb, gain;
    const splfm_wt_t *tA, *tB;
    if (!n)
        return;
    if (s->stage == 0 && s->env < K(1e-5)) {
        for (i = 0; i < n; i++)
            out[i] = 0;
#ifdef SPLFM_REF
        s->lfo_phase += (real)p[SPLFM_LFO_RATE] * (real)n / sr;   /* the LFO runs on: in phase between notes */
        s->lfo_phase -= R_FLOOR(s->lfo_phase);
#else
        s->lfo_phase += PINC(p[SPLFM_LFO_RATE] / sr) * n;        /* (n x the per-sample step: as the loop below) */
#endif
        return;
    }
    dest = (int32_t)p[SPLFM_LFO_DEST];
    shape = (int32_t)p[SPLFM_LFO_SHAPE];
    ri = iround(p[SPLFM_RATIO]);
    ratio = RATIOS[ri < 0 ? 0 : ri > 9 ? 9 : ri];
    attack_inc = 1 / maxr(1, (real)p[SPLFM_ATTACK] * sr);
    decay_coef = R_EXP(-4 / maxr(1, (real)p[SPLFM_DECAY] * sr));
    rel_coef = R_EXP(-4 / maxr(1, (real)p[SPLFM_RELEASE] * sr));
    mod_decay_coef = R_EXP(-4 / maxr(1, (real)p[SPLFM_DECAY] * K(0.6) * sr));
    lfo_inc = PINC((real)p[SPLFM_LFO_RATE] / sr);

    /* block-rate pitch */
    lfo_now = lfo(s, shape) * s->s_lfoamt;
    semis = (real)(s->note - 69) + (real)p[SPLFM_SEMI] + (real)p[SPLFM_OCTAVE] * 12 + s->s_fine / 100 + (real)s->bend +
            (dest == 1 ? lfo_now * 2 : 0);
    target = 440 * R_EXP2(semis / 12);
    s->freq += (target - s->freq) * K(0.5);
    f = s->freq;
    inc = PINC(f / sr);
    mod_inc = PINC(f * ratio / sr);
    mip = f < 220 ? 0 : f < 900 ? 1 : 2;

    /* the filter's coefficients, once a span (TPT SVF, Zavalishin) */
    fc = s->s_cutoff * (dest == 3 ? R_EXP2(lfo_now * K(2.5)) : 1);
    fc = fc < 30 ? 30 : fc > sr * K(0.45) ? sr * K(0.45) : fc;
    g = R_TAN(R_PI * fc / sr);
    k = 2 - K(1.9) * s->s_res;
    a1 = 1 / (1 + g * (g + k));
    a2 = g * a1;
    a3 = g * a2;

    wt = s->s_wt + (dest == 0 ? lfo_now * K(0.5) : 0);
    wt = (wt < 0 ? 0 : wt > 1 ? 1 : wt) * (real)(FRAMES - 1u);
    fi = (int32_t)R_FLOOR(wt);
    if (fi > (int32_t)FRAMES - 2)
        fi = (int32_t)FRAMES - 2;
    ff = wt - fi;
    tA = s->wt + ((uint32_t)mip * FRAMES + (uint32_t)fi) * STRIDE;
    tB = tA + STRIDE;
    index = (s->s_fm + (dest == 2 ? lfo_now * K(0.5) : 0)) * K(3.2);
    fb = s->s_fb * K(1.2);
    gain = s->s_level * s->vel * K(0.55) * WT_SCALE;   /* (the int16 tables' scale folded in) */

    for (i = 0; i < n; i++) {
        real mod, idx, ph, pos, fr, va, vb, x, v1, v2, v3;
        int32_t j;
        /* envelopes */
        if (s->stage == 1) {
            s->env += attack_inc;
            if (s->env >= 1) {
                s->env = 1;
                s->stage = 2;
            }
        } else if (s->stage == 2) {
            s->env = p[SPLFM_SUSTAIN] + (s->env - p[SPLFM_SUSTAIN]) * decay_coef;
        } else if (s->stage == 3) {
            s->env *= rel_coef;
            if (s->env < K(1e-5)) {
                s->env = 0;
                s->stage = 0;
            }
        }
        s->mod_env *= s->stage == 3 ? rel_coef : mod_decay_coef;
        FLUSH(s->env);
        FLUSH(s->mod_env);

        /* the modulator: a sine with self-feedback */
        mod = R_SIN(2 * R_PI * PH(s->mod_phase) + fb * s->mod_prev);
        s->mod_prev = mod;
        idx = index * (1 - s->s_openv + s->s_openv * s->mod_env);

        /* the carrier: the phase-modulated wavetable, between frames and samples (the index clamped: a tiny
         * negative phase can round to 1.0, Sprint 3e) */
        ph = PH(s->phase) + mod * idx * K(0.16);
        ph -= R_FLOOR(ph);
        pos = ph * SIZE;
        j = (int32_t)pos;
        if (j >= (int32_t)SIZE)
            j = (int32_t)SIZE - 1;
        if (j < 0)
            j = 0;
        fr = pos - j;
        va = tA[j] + (tA[j + 1] - tA[j]) * fr;
        vb = tB[j] + (tB[j + 1] - tB[j]) * fr;
        x = (va + (vb - va) * ff) * s->env * gain;

        /* the low-pass SVF */
        v3 = x - s->ic2;
        v1 = a1 * s->ic1 + a2 * v3;
        v2 = s->ic2 + a2 * s->ic1 + a3 * v3;
        s->ic1 = 2 * v1 - s->ic1;
        s->ic2 = 2 * v2 - s->ic2;
        FLUSH(s->ic1);
        FLUSH(s->ic2);
        out[i] = (float)v2;

        ph_step(&s->phase, inc);
        ph_step(&s->mod_phase, mod_inc);
        if (ph_step(&s->lfo_phase, lfo_inc))     /* a new LFO cycle: a new S&H value */
            s->sh = rnd(s) * 2 - 1;
    }
    /* the safety net: a non-finite value never latches the voice silent */
    if (bad(s->ic1) || bad(s->ic2) || bad(s->mod_prev) || bad(s->freq)) {
        s->ic1 = s->ic2 = s->mod_prev = 0;
        s->freq = 440 * R_EXP2((real)(s->note - 69) / 12);
        for (i = 0; i < n; i++)
            out[i] = 0;
    }
}

/* ---------------------------------------------------------------------- fx --- */
/* the drive's 2x oversampler: a 31-tap Kaiser half-band (beta 7: -0.27 dB at 17.6 kHz, -30 dB from 26.5 kHz); its
 * even taps (the odd ones are 0 but the centre, 0.5) */
static const float HB[16] = {
    -1.258541307e-04f, 1.064443005e-03f, -3.772257231e-03f, 9.803523146e-03f, -2.159067148e-02f, 4.398647160e-02f,
    -9.308523723e-02f, 3.137195823e-01f, 3.137195823e-01f, -9.308523723e-02f, 4.398647160e-02f, -2.159067148e-02f,
    9.803523146e-03f, -3.772257231e-03f, 1.064443005e-03f, -1.258541307e-04f};

static float shape(const splfm_t *s, float x)   /* the WaveShaper: its input clamped to its curve's [-1, 1] */
{
    float pos = (clampf(x, -1.0f, 1.0f) + 1.0f) * (0.5f * (float)SPLFM_DRIVE_N), fr;
    int32_t i = (int32_t)pos;
    if (i > (int32_t)SPLFM_DRIVE_N - 1)
        i = (int32_t)SPLFM_DRIVE_N - 1;
    fr = pos - (float)i;
    return s->drive_lut[i] + (s->drive_lut[i + 1] - s->drive_lut[i]) * fr;
}

/* the half-band on 16 history values h[1..16] (h[16] the latest), by its symmetric pairs, written out (a loop of 8
 * costs a third more on a single-issue CPU) */
static float hb16(const float *h)
{
    return HB[0] * (h[16] + h[1]) + HB[1] * (h[15] + h[2]) + HB[2] * (h[14] + h[3]) + HB[3] * (h[13] + h[4]) +
           HB[4] * (h[12] + h[5]) + HB[5] * (h[11] + h[6]) + HB[6] * (h[10] + h[7]) + HB[7] * (h[9] + h[8]);
}

static float drive(splfm_t *s, float x)
{
    /* up: y[2n] = 2 sum HB[m] x[n-m], y[2n+1] = x[n-7]; shape both; down: d = sum HB[m] w0[n-m] + 0.5 w1[n-8].
     * The half-band is symmetric (HB[m] = HB[15-m]): 8 multiplies a filter, on pairs. The 16 latest x are
     * xh[i0+1 .. i0+16] (x[n-m] at xh[i0+16-m]); the same for w0 */
    float *xh = s->up_z, *w0 = s->dn_z, *w1 = s->dn_z + 32;
    uint32_t i0 = s->up_i;
    float y0, y1, d;
    xh[i0] = xh[i0 + 16u] = x;
    y0 = 2.0f * hb16(xh + i0);
    y1 = xh[i0 + 9u];
    w0[i0] = w0[i0 + 16u] = shape(s, y0);
    w1[i0] = shape(s, y1);
    d = hb16(w0 + i0) + 0.5f * w1[(i0 - 8u) & 15u];
    s->up_i = (i0 + 1u) & 15u;
    return d;
}

/* where to read dt samples ago (dt < len, so one wrap at most): the sample and the next, and between them */
static void dl_at(uint32_t len, uint32_t pos, float dt, uint32_t *i0, uint32_t *i1, float *fr)
{
    float r = (float)pos - dt;
    uint32_t i;
    if (r < 0.0f)
        r += (float)len;
    i = (uint32_t)r;
    if (i >= len)                        /* (r just under len rounds up to it) */
        i = len - 1u;
    *fr = r - (float)i;
    *i0 = i;
    *i1 = i + 1u < len ? i + 1u : 0u;
}
static float dl_read(const int16_t *b, uint32_t i0, uint32_t i1, float fr)
{
    float a = b[i0], c = b[i1];
    return (a + (c - a) * fr) * (1.0f / DL_SCALE);
}

static int16_t dl_word(float v)
{
    v *= DL_SCALE;
    v = clampf(v, -32767.0f, 32767.0f);
    return (int16_t)iround(v);
}

/* setTargetAtTime, a sample: v += (t - v) c. A float one-pole stalls short of its target once its step is under
 * half an ulp (the delay time at 11025 samples: a sample short), so a step that changes nothing lands on t */
static void glide(float *v, float t, float c)
{
    float nv = *v + (t - *v) * c;
    *v = nv == *v ? t : nv;
}

void splfm_fx(splfm_t *s, const float *mono, float *l, float *r, uint32_t n)
{
    uint32_t i;
    float t_drive, t_dry, t_wet, t_fb, t_dt;
    int settled;
    float cg = (float)(1 - R_EXP((real)(-1.0f / (0.02f * s->sr))));   /* setTargetAtTime: tau 20 ms, 50 ms */
    float ct = (float)(1 - R_EXP((real)(-1.0f / (0.05f * s->sr))));
    fx_targets(s, &t_drive, &t_dry, &t_wet, &t_fb, &t_dt);
    settled = s->g_drive == t_drive && s->g_dry == t_dry && s->g_wet == t_wet && s->g_fb == t_fb && s->d_time == t_dt;
    for (i = 0; i < n; i++) {
        float x, yl, yr, inl, inr, fr;
        uint32_t i0, i1;
        if (!settled) {                  /* (once at their targets, the glides stay there: skipped) */
            glide(&s->g_drive, t_drive, cg);
            glide(&s->g_dry, t_dry, cg);
            glide(&s->g_wet, t_wet, cg);
            glide(&s->g_fb, t_fb, cg);
            glide(&s->d_time, t_dt, ct);
        }
        x = mono[i];
        FLUSH(x);
        x = drive(s, x) * s->g_drive;
        /* the ping-pong: send -> L; L -> fb -> R; R -> fb -> L */
        dl_at(s->dlen, s->dpos, s->d_time, &i0, &i1, &fr);   /* (one position for both channels) */
        yl = dl_read(s->dl, i0, i1, fr);
        yr = dl_read(s->dr, i0, i1, fr);
        inl = x + s->g_fb * yr;
        inr = s->g_fb * yl;
        s->dl[s->dpos] = dl_word(inl);
        s->dr[s->dpos] = dl_word(inr);
        s->dpos = s->dpos + 1u < s->dlen ? s->dpos + 1u : 0u;
        l[i] = (x * s->g_dry + yl * s->g_wet) * s->out_gain;
        r[i] = (x * s->g_dry + yr * s->g_wet) * s->out_gain;
    }
    for (i = 0; i < 48u; i++)            /* the oversampler's state: never non-finite */
        if ((i < 32u && bad(s->up_z[i])) || bad(s->dn_z[i])) {
            for (i = 0; i < 32u; i++)
                s->up_z[i] = 0.0f;
            for (i = 0; i < 48u; i++)
                s->dn_z[i] = 0.0f;
            break;
        }
}

void splfm_process(splfm_t *s, float *l, float *r, uint32_t n)
{
    float mono[SPLFM_BLOCK];
    while (n) {
        uint32_t m = n < SPLFM_BLOCK ? n : SPLFM_BLOCK;
        splfm_voice_begin(s);
        splfm_voice_render(s, mono, m);
        splfm_fx(s, mono, l, r, m);
        l += m;
        r += m;
        n -= m;
    }
}

void splfm_limit(splfm_t *s, float *l, float *r, uint32_t n, float ceiling)
{
    uint32_t i;
    float rel = (float)(1 - R_EXP((real)(-1.0f / (0.12f * s->sr))));
    for (i = 0; i < n; i++) {
        float a = l[i] < 0 ? -l[i] : l[i], b = r[i] < 0 ? -r[i] : r[i], pk = a > b ? a : b;
        float want = pk > ceiling ? ceiling / pk : 1.0f;        /* instant down; back up over 120 ms */
        s->lim_g = want < s->lim_g ? want : s->lim_g + (want - s->lim_g) * rel;
        l[i] = clampf(l[i] * s->lim_g, -ceiling, ceiling);
        r[i] = clampf(r[i] * s->lim_g, -ceiling, ceiling);
    }
}
