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
#define R_LOG2F(x) log2(x)
#define R_SQRT(x) sqrt(x)
#define R_PI 3.14159265358979323846
#else                                    /* the device build: float, fm1-base's fastmath (no libm) */
#include "fastmath.h"
#define R_SIN(x) fm_sinf(x)
#define R_TAN(x) fm_tanf(x)
#define R_EXP(x) fm_expf(x)
#define R_EXP2(x) fm_exp2f(x)
#define R_FLOOR(x) fm_floorf(x)
#define R_TANH(x) fm_tanhf(x)
#define R_LOG2F(x) fm_log2f(x)
#define R_SQRT(x) fm_sqrtf(x)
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

/* the bank (Phase F2b): 15 more tables, each 32 frames of additive recipes (a harmonic's amplitude, sine or cosine,
 * as the frame moves 0..1), in the same band-limited levels and peak-normalised as table 0 */
const char *const SPLFM_TABLE_NAMES[SPLFM_NTABLES] = {
    "BASIC", "PWM", "ORGAN", "HOLLOW", "VOWEL", "CHOIR", "HARMONIC", "GROWL",
    "METAL", "DIGITAL", "COMB", "FM SWEEP", "NOISE BAND", "GLASS", "SUB", "CLANG"};

static real gauss(real x, real w) { return R_EXP(-(x * x) / (2 * w * w)); }
static uint32_t hash32(uint32_t x) { x ^= x >> 16; x *= 0x7FEB352Du; x ^= x >> 15; x *= 0x846CA68Bu; x ^= x >> 16; return x; }
static real bessel_j(uint32_t n, real x)    /* J_n(x), by its series (x <= 4 here) */
{
    real term = 1, sum, half = x / 2;
    uint32_t k;
    for (k = 1; k <= n; k++)
        term *= half / (real)k;
    sum = term;
    for (k = 1; k < 40u; k++) {
        term *= -(half * half) / ((real)k * (real)(n + k));
        sum += term;
        if (term < K(1e-9) && term > -K(1e-9))
            break;
    }
    return sum;
}

/* harmonic h's amplitude in table id at frame f (t = its place, 0..1); *cosine: a cosine term */
static real recipe(uint32_t id, real t, uint32_t h, uint32_t f, int *cosine)
{
    static const float VOW[5][2] = {{800, 1150}, {400, 1600}, {300, 2300}, {500, 900}, {330, 700}};   /* A E I O U, Hz */
    real hr = (real)h;
    *cosine = 0;
    switch (id) {
    case 1: {                            /* PWM: a pulse narrowing from square to 5 % */
        real w = K(0.5) - K(0.45) * t;
        *cosine = 1;
        return 2 / (R_PI * hr) * R_SIN(R_PI * hr * w);
    }
    case 2: {                            /* ORGAN: drawbars pulled out one by one */
        static const uint8_t BAR[9] = {1, 2, 3, 4, 5, 6, 8, 10, 12};
        uint32_t i;
        for (i = 0; i < 9u; i++)
            if (BAR[i] == h) {
                real on = t * 9 - (real)i + 1;
                on = on < 0 ? 0 : on > 1 ? 1 : on;
                return on * (i == 0 ? 1 : K(0.75) - K(0.04) * (real)i);
            }
        return 0;
    }
    case 3: {                            /* HOLLOW: odd harmonics, soft (triangle-ish) to bright */
        real pw = 2 - K(1.3) * t;
        if (!(h & 1u))
            return 0;
        return R_EXP2(-pw * R_LOG2F(hr)) * ((((h - 1u) / 2u) & 1u) ? -1 : 1);
    }
    case 4: case 5: {                    /* VOWEL A E I O U; CHOIR: AH to OO, wider and darker */
        real pos = t * 4, fr, f1, f2, w = id == 4 ? K(1.3) : K(2.2), a;
        uint32_t v, v2;
        if (id == 5) {
            v = 0, v2 = 4, fr = t;       /* A to U, directly */
        } else {
            v = (uint32_t)pos;
            if (v > 3u)
                v = 3u;
            fr = pos - (real)v;
            v2 = v + 1u;
        }
        f1 = ((real)VOW[v][0] + ((real)VOW[v2][0] - (real)VOW[v][0]) * fr) / 130;   /* in harmonics of a 130 Hz note */
        f2 = ((real)VOW[v][1] + ((real)VOW[v2][1] - (real)VOW[v][1]) * fr) / 130;
        a = gauss(hr - f1, w) + K(0.6) * gauss(hr - f2, w * K(1.4)) + K(0.08) / hr;
        return id == 5 ? a / R_SQRT(hr) : a;
    }
    case 6:                              /* HARMONIC: one harmonic sweeping up over the fundamental */
        return (h == 1u ? K(0.6) : 0) + gauss(hr - (2 + t * 30), K(0.6));
    case 7: {                            /* GROWL: a saw, a resonance moving through it, its upper part flipping */
        real a = (1 / hr) * (1 + 4 * gauss(hr - (2 + t * 18), K(1.8)));
        return (h > 2u + (uint32_t)(t * 10) && (h & 1u)) ? -a : a;
    }
    case 8: {                            /* METAL: sparse bell partials, the high ones rising */
        static const uint8_t P[10] = {1, 3, 7, 11, 17, 23, 29, 37, 41, 47};
        uint32_t i;
        for (i = 0; i < 10u; i++)
            if (P[i] == h)
                return i == 0 ? 1 : (K(0.15) + K(0.85) * t) * R_EXP(-(real)i * (K(0.5) - K(0.35) * t));
        return 0;
    }
    case 9: {                            /* DIGITAL: signs from bit patterns of the frame: it changes in steps */
        uint32_t bits = (h * (2u * f + 3u)) ^ (f << 1);
        bits ^= bits >> 4;
        bits ^= bits >> 2;
        bits ^= bits >> 1;
        return ((bits & 1u) ? -1 : 1) * R_EXP2(-(K(1.3) - K(0.7) * t) * R_LOG2F(hr));   /* (brighter as it goes) */
    }
    case 10: {                           /* COMB: a saw through a comb whose delay sweeps (a phaser in a frame) */
        real c = R_SIN(R_PI * hr * (K(0.02) + t * K(0.48)) + R_PI / 2);
        return (c < 0 ? -c : c) / hr;
    }
    case 11: {                           /* FM SWEEP: sin(x + b sin x), b 0 .. 4, by its Bessel coefficients */
        real b = t * 4;
        return bessel_j(h - 1u, b) + ((h & 1u) ? -1 : 1) * bessel_j(h + 1u, b);
    }
    case 12: {                           /* NOISE BAND: a band of random-signed partials, moving up */
        uint32_t r = hash32(h * 0x9E3779B9u + 17u);
        real a = K(0.3) + K(0.7) * (real)(r & 255u) / 255;
        return ((r >> 8) & 1u ? -a : a) * gauss(hr - (3 + t * 28), 4) + (h == 1u ? K(0.3) : 0);
    }
    case 13:                             /* GLASS: the fundamental and a sparse high cluster, brightening */
        if (h == 1u)
            return 1;
        return (h >= 9u && (hash32(h + 99u) & 3u) == 0u) ? t * K(0.7) * gauss(hr - 24, 10) + K(0.05) : 0;
    case 14:                             /* SUB: fundamental and octave, a saw tail growing in */
        return h == 1u ? 1 : h == 2u ? K(0.5) * t : t * t / (hr * R_SQRT(hr));
    case 15: {                           /* CLANG: partials near a stretched series: close to inharmonic */
        real m = K(1.2) + K(1.6) * t, q = hr / m;   /* (x 1.2 .. 2.8) */
        q -= R_FLOOR(q + K(0.5));
        return (q < K(0.14) && q > -K(0.14)) ? 1 / R_SQRT(hr) : h == 1u ? K(0.5) : 0;
    }
    }
    return 0;
}

void splfm_table_build(splfm_wt_t *wt, float *scratch, uint32_t id)
{
    float *sn = scratch, *tab = scratch + SIZE;
    uint32_t i, m, f, h;
    if (id == 0u || id >= SPLFM_NTABLES) {
        splfm_tables(wt, scratch);
        return;
    }
    for (i = 0; i < SIZE; i++)
        sn[i] = (float)R_SIN(K(2.0) * R_PI * (real)i / (real)SIZE);
    for (m = 0; m < SPLFM_WT_MIPS; m++) {
        uint32_t H = MIPS[m];
        for (f = 0; f < FRAMES; f++) {
            real t = (real)f / (real)(FRAMES - 1u), peak = 0, norm;
            float coef[49];
            uint8_t cosine[49];
            splfm_wt_t *out = wt + (m * FRAMES + f) * STRIDE;
            for (h = 1; h <= H; h++) {
                int c;
                coef[h] = (float)recipe(id, t, h, f, &c);
                cosine[h] = (uint8_t)c;
            }
            for (i = 0; i < SIZE; i++) {
                real s0 = 0;
                for (h = 1; h <= H; h++)
                    if (coef[h] != 0.0f)
                        s0 += (real)coef[h] * (real)sn[(i * h + (cosine[h] ? SIZE / 4u : 0u)) % SIZE];
                tab[i] = (float)s0;
                if ((s0 < 0 ? -s0 : s0) > peak)
                    peak = s0 < 0 ? -s0 : s0;
            }
            norm = peak > K(1e-6) ? 1 / peak : 1;
            for (i = 0; i < SIZE; i++) {
#ifdef SPLFM_WT_FLOAT
                out[i] = (float)((real)tab[i] * norm);
#else
                out[i] = (int16_t)iround((float)((real)tab[i] * norm) * 32767.0f);
#endif
            }
            out[SIZE] = out[0];
        }
    }
}

int32_t splfm_table_wanted(const splfm_t *s) { return s->table_need; }
void splfm_table_done(splfm_t *s, uint32_t id)
{
    s->table_built = (int32_t)id;
    s->table_need = -1;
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
    {"voices", 0, 2, 0, 1},           {"unison", 1, 7, 1, 1},        {"detune", 0, 1, 0.3f, 0},
    {"spread", 0, 1, 0.6f, 0},
    {"subLevel", 0, 1, 0, 0},         {"subOct", -2, -1, -1, 1},     {"subShape", 0, 1, 0, 1},
    {"noiseLevel", 0, 1, 0, 0},       {"noiseColor", 0, 1, 0.3f, 0}, {"noiseTrack", 0, 1, 0, 0},
    {"table", 0, SPLFM_NTABLES - 1, 0, 1}, {"warp", 0, 3, 0, 1},      {"warpAmt", 0, 1, 0, 0},
    {"filterType", 0, 4, 0, 1},       {"filterDrive", 0, 1, 0, 0},   {"keyTrack", 0, 1, 0, 0},
    {"menvAttack", 0.001f, 2, 0.001f, 0}, {"menvDecay", 0.01f, 4, 0.4f, 0}, {"menvSustain", 0, 1, 0, 0},
    {"menvRelease", 0.005f, 4, 0.3f, 0}, {"menvDest", 0, SPLFM_NMT - 1, SPLFM_MT_CUTOFF, 1}, {"menvAmt", -1, 1, 0, 0},
    {"mod1Src", 0, SPLFM_NMSRC - 1, 0, 1}, {"mod1Dest", 0, SPLFM_NMT - 1, SPLFM_MT_CUTOFF, 1}, {"mod1Amt", -1, 1, 0, 0},
    {"mod2Src", 0, SPLFM_NMSRC - 1, 0, 1}, {"mod2Dest", 0, SPLFM_NMT - 1, SPLFM_MT_CUTOFF, 1}, {"mod2Amt", -1, 1, 0, 0},
    {"mod3Src", 0, SPLFM_NMSRC - 1, 0, 1}, {"mod3Dest", 0, SPLFM_NMT - 1, SPLFM_MT_CUTOFF, 1}, {"mod3Amt", -1, 1, 0, 0},
    {"mod4Src", 0, SPLFM_NMSRC - 1, 0, 1}, {"mod4Dest", 0, SPLFM_NMT - 1, SPLFM_MT_CUTOFF, 1}, {"mod4Amt", -1, 1, 0, 0},
    {"mod5Src", 0, SPLFM_NMSRC - 1, 0, 1}, {"mod5Dest", 0, SPLFM_NMT - 1, SPLFM_MT_CUTOFF, 1}, {"mod5Amt", -1, 1, 0, 0},
    {"mod6Src", 0, SPLFM_NMSRC - 1, 0, 1}, {"mod6Dest", 0, SPLFM_NMT - 1, SPLFM_MT_CUTOFF, 1}, {"mod6Amt", -1, 1, 0, 0},
    {"mod7Src", 0, SPLFM_NMSRC - 1, 0, 1}, {"mod7Dest", 0, SPLFM_NMT - 1, SPLFM_MT_CUTOFF, 1}, {"mod7Amt", -1, 1, 0, 0},
    {"mod8Src", 0, SPLFM_NMSRC - 1, 0, 1}, {"mod8Dest", 0, SPLFM_NMT - 1, SPLFM_MT_CUTOFF, 1}, {"mod8Amt", -1, 1, 0, 0},
    {"lfoSync", 0, SPLFM_NSYNC - 1, 0, 1}, {"lfo2Rate", 0.05f, 20, 1, 0}, {"lfo2Shape", 0, 3, 0, 1},
    {"lfo2Sync", 0, SPLFM_NSYNC - 1, 0, 1}, {"lfo2Mode", 0, 1, 0, 1}, {"lfo2Dest", 0, SPLFM_NMT - 1, SPLFM_MT_CUTOFF, 1},
    {"lfo2Amt", -1, 1, 0, 0},         {"bpm", 40, 240, 120, 1},
    {"glideMode", 0, 2, 0, 1},        {"glideTime", 0.005f, 2, 0.1f, 0},
    {"chorusMix", 0, 1, 0, 0},        {"chorusRate", 0.05f, 5, 0.6f, 0}, {"reverbMix", 0, 1, 0, 0},
    {"reverbSize", 0, 1, 0.5f, 0},    {"ott", 0, 1, 0, 0},           {"delaySync", 0, SPLFM_NSYNC - 1, 0, 1},
    {"swing", 0, 0.5f, 0, 0},         {"arpMode", 0, 3, 0, 1},       {"arpRate", 0, 5, 3, 1},
    {"arpOct", 1, 4, 1, 1},           {"arpGate", 0.05f, 1, 0.8f, 0}, {"midiCh", 0, 16, 0, 1},
    {"scale", 0, 5, 5, 1},            {"root", 0, 11, 0, 1},
    {"sync", 0, 2, 2, 1},
};
const char *const SPLFM_MT_NAMES[SPLFM_NMT] = {"PITCH", "WT POS", "FM AMT", "FM FB", "CUTOFF",
                                               "RES",   "LEVEL",  "WARP",   "SUB",   "NOISE"};
const char *const SPLFM_MSRC_NAMES[SPLFM_NMSRC] = {"OFF", "MOD ENV", "LFO 1", "LFO 2"};
const char *const SPLFM_SYNC_NAMES[SPLFM_NSYNC] = {"OFF", "1/32", "1/16T", "1/16", "1/16D", "1/8T", "1/8", "1/8D",
                                                   "1/4T", "1/4", "1/4D", "1/2T", "1/2", "1/2D", "1 BAR", "2 BARS",
                                                   "4 BARS"};
/* the note values in beats (T: two thirds, D: one and a half) */
static const float SYNC_BEATS[SPLFM_NSYNC] = {0, 0.125f, 1.0f / 6.0f, 0.25f, 0.375f, 1.0f / 3.0f, 0.5f, 0.75f,
                                              2.0f / 3.0f, 1, 1.5f, 4.0f / 3.0f, 2, 3, 4, 8, 16};

/* the fx targets from the fx parameters (engine.ts set()) */
static void fx_targets(splfm_t *s, float *drive, float *dry, float *wet, float *fb, float *dt)
{
    float d = s->p[SPLFM_DRIVE], mx = s->p[SPLFM_MIX];
    *drive = 1.0f / (1.0f + d * 0.9f);
    *dry = 1.0f - mx * 0.35f;
    *wet = mx * 0.9f;
    *fb = FEEDBACKS[iround(clampf(s->p[SPLFM_FEEDBACK], 0, 3))];
    *dt = DELAY_TIMES[iround(clampf(s->p[SPLFM_DELAY_TIME], 0, 3))] * s->sr;
    {
        int32_t k = iround(s->p[SPLFM_DELAY_SYNC]);
        if (k > 0 && k < (int32_t)SPLFM_NSYNC) {   /* a note value at BPM; over the line's 0.5 s: halved till it fits */
            float t = 60.0f / s->p[SPLFM_BPM] * SYNC_BEATS[k];
            while (t > SPLFM_DELAY_MAX_S)
                t *= 0.5f;
            *dt = t * s->sr;
        }
    }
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

static void release_all(splfm_t *s)
{
    uint32_t i;
    for (i = 0; i < SPLFM_MAX_VOICES; i++) {
        s->v[i].gate = 0;
        if (s->v[i].stage != 0)
            s->v[i].stage = 3;
    }
}

void splfm_set(splfm_t *s, uint32_t id, float v)
{
    const splfm_param_t *d;
    float old;
    if (id >= SPLFM_NPARAM || bad(v))
        return;
    d = &SPLFM_PARAMS[id];
    old = s->p[id];
    s->p[id] = clampf(v, d->min, d->max);
    if (id == SPLFM_DRIVE)
        drive_curve(s);
    if (id == SPLFM_VOICES && iround(s->p[id]) != iround(old))   /* another voice mode: what sounds lets go */
        release_all(s);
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
    s->pl.cur = -1;                      /* (the player: no arp note, none ending) */
    s->pl.off_in = -1;
    s->pl.rng = 0x2F6B0D3Bu;
    {                                    /* (the sequencer: 16 rests, stopped) */
        uint32_t i;
        for (i = 0; i < SPLFM_STEPS; i++)
            s->sq.note[i] = -1;
    }
    s->sq.len = SPLFM_STEPS;
    s->sq.cur = s->sq.shown = -1;
    s->sq.off_in = -1;
    for (i = 0; i < SPLFM_NPARAM; i++)
        s->p[i] = SPLFM_PARAMS[i].def;
    smooth_snap(s);
    s->note = 60;
    for (i = 0; i < SPLFM_MAX_VOICES; i++) {
        s->v[i].note = 60;
        s->v[i].vel = 1;
        s->v[i].freq = 261.6f;
        s->v[i].nrng = 0x1234567u + i * 0x9E3779B9u;
    }
    s->rng = 0x2545F491u;
    s->l2rng = 0x6C8E9CF5u;
    s->urng = 0x9E3779B9u;
    s->uni_cap = 4u;
    s->table_built = 0;                  /* (the caller filled table 0) */
    s->table_need = -1;
    s->tfade = 1.0f;
    for (i = 0; i <= SIZE; i++)
#ifdef SPLFM_WT_FLOAT
        s->sine[i] = (float)R_SIN(K(2.0) * R_PI * (real)(i % SIZE) / (real)SIZE);
#else
        s->sine[i] = (int16_t)iround((float)R_SIN(K(2.0) * R_PI * (real)(i % SIZE) / (real)SIZE) * 32767.0f);
#endif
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
static int32_t mode_of(const splfm_t *s) { return iround(s->p[SPLFM_VOICES]); }   /* 0 MONO, 1 POLY, 2 ECO */
static uint32_t voices_of(int32_t mode) { return mode == 2 ? 8u : mode == 1 ? 4u : 1u; }
static int idle(const splfm_voice_t *v) { return v->stage == 0 && v->env < K(1e-5); }

static uint32_t urand(splfm_t *s)        /* the unison copies' start phases (not the S&H's numbers) */
{
    uint32_t x = s->urng;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    s->urng = x;
    return x;
}

static real l2rnd(splfm_t *s);
static void trigger(splfm_t *s, splfm_voice_t *v, int32_t n, float vel, int retrigger, int legato)
{
    /* glide: from the last note's pitch, where it is now (a glide cut short goes on from where it got to) */
    int32_t gm = iround(s->p[SPLFM_GLIDE_MODE]);
    real gs = 0;
    if (gm > 0 && s->gl_have && (gm == 1 || legato)) {
        const splfm_voice_t *pv = &s->v[s->last % SPLFM_MAX_VOICES];
        gs = (real)(pv->note - n) + pv->gsemi;
        if (bad(gs) || gs > 127 || gs < -127)
            gs = 0;
    }
    v->gsemi = gs;
    s->gl_have = 1;
    v->note = n;
    v->vel = vel;
    s->note = n;
    s->last = (uint32_t)(v - s->v);
    if (retrigger) {
        v->stage = 1;                    /* attack rises from the current level: no click */
        v->mod_env = 1;
        v->mstage = 1;                   /* (the MOD ENV too) */
        v->l2_phase = 0;                 /* (LFO 2, RETRIG: from the top) */
        v->l2_sh = l2rnd(s);
        if (v->env < K(0.0001)) {
            uint32_t u;
            v->phase[0] = 0;             /* the centre copy from 0, as the website's voice; the others anywhere
                                          * (copies in step would start as one loud wave, then beat apart) */
            for (u = 1; u < SPLFM_MAX_UNISON; u++)
#ifdef SPLFM_REF
                v->phase[u] = (double)(urand(s) >> 8) * (1.0 / 16777216.0);
#else
                v->phase[u] = urand(s);
#endif
            v->mod_phase = 0;
            v->sub_phase = 0;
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

/* POLY and ECO: the note's own voice again, else a free one, else the quietest letting go, else the oldest held */
static splfm_voice_t *voice_for(splfm_t *s, int32_t note, uint32_t nv)
{
    splfm_voice_t *best = 0;
    uint32_t i;
    for (i = 0; i < nv; i++)
        if (s->v[i].gate && s->v[i].note == note)
            return &s->v[i];
    for (i = 0; i < nv; i++)
        if (idle(&s->v[i]) && (!best || s->v[i].age < best->age))
            best = &s->v[i];
    if (best)
        return best;
    for (i = 0; i < nv; i++)
        if (s->v[i].stage == 3 && (!best || s->v[i].env < best->env))
            best = &s->v[i];
    if (best)
        return best;
    for (i = 0; i < nv; i++)
        if (!best || s->v[i].age < best->age)
            best = &s->v[i];
    return best;
}

void splfm_note_on(splfm_t *s, int32_t note, float vel)
{
    int32_t mode = mode_of(s);
    held_remove(s, note);
    if (s->nheld == SPLFM_MAX_HELD)      /* full: the oldest goes */
        held_remove(s, s->held[0]);
    s->held[s->nheld++] = note;
    vel = bad(vel) ? 1.0f : clampf(vel, 0, 1);
    if (mode == 0) {
        splfm_voice_t *v = &s->v[0];
        trigger(s, v, note, vel, v->stage == 0 || v->stage == 3 || s->p[SPLFM_RETRIG] >= 0.5f, s->nheld > 1u);
        v->gate = 1;
        v->age = ++s->clock;
    } else {
        splfm_voice_t *v = voice_for(s, note, voices_of(mode));
        if (v->env < K(0.0001))          /* a fresh voice starts on its pitch (MONO glides there, as the website) */
            v->freq = 440 * R_EXP2(((real)(note - 69) + (real)s->p[SPLFM_SEMI] + (real)s->p[SPLFM_OCTAVE] * 12 +
                                    s->s_fine / 100 + (real)s->bend) / 12);
        trigger(s, v, note, vel, 1, s->nheld > 1u);
        v->gate = 1;
        v->age = ++s->clock;
    }
}

void splfm_note_off(splfm_t *s, int32_t note)
{
    held_remove(s, note);
    if (mode_of(s) == 0) {
        splfm_voice_t *v = &s->v[0];
        if (s->nheld == 0) {
            v->gate = 0;
            if (v->stage != 0)
                v->stage = 3;
        } else if (note == v->note) {
            trigger(s, v, s->held[s->nheld - 1u], v->vel, 0, 1);   /* back to the note held before: legato */
        }
    } else {
        uint32_t i;
        for (i = 0; i < SPLFM_MAX_VOICES; i++)
            if (s->v[i].gate && s->v[i].note == note) {
                s->v[i].gate = 0;
                if (s->v[i].stage != 0)
                    s->v[i].stage = 3;
            }
    }
}

void splfm_all_off(splfm_t *s)
{
    s->nheld = 0;
    s->pl.nphys = s->pl.nheld = 0;       /* (the player's keys and the arp's chord, latched or not) */
    s->pl.cur = -1;
    s->pl.off_in = -1;
    s->sq.cur = -1;                      /* (the sequencer plays on: its note is gone) */
    s->sq.off_in = -1;
    release_all(s);
}

void splfm_bend(splfm_t *s, float st) { s->bend = bad(st) ? 0.0f : st; }

float splfm_freq(const splfm_t *s) { return (float)s->v[s->last < SPLFM_MAX_VOICES ? s->last : 0u].freq; }

uint32_t splfm_active(const splfm_t *s)
{
    uint32_t i, n = 0;
    for (i = 0; i < SPLFM_MAX_VOICES; i++)
        n += !idle(&s->v[i]);
    return n;
}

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

/* an LFO's rate in Hz: its RATE, or its note value at the patch's BPM */
static float lfo_hz(const splfm_t *s, uint32_t rate, uint32_t sync)
{
    int32_t k = iround(s->p[sync]);
    if (k <= 0 || k >= (int32_t)SPLFM_NSYNC)
        return s->p[rate];
    return s->p[SPLFM_BPM] / (60.0f * SYNC_BEATS[k]);
}
/* LFO 2: a shape at a phase (as lfo()), and its phase on n samples (1: a new cycle began) */
static real lfo2_at(real ph, int32_t shape, real sh)
{
    switch (shape) {
    case 1: return ph < K(0.5) ? ph * 4 - 1 : 3 - ph * 4;
    case 2: return ph < K(0.5) ? 1 : -1;
    case 3: return sh;
    default: return R_SIN(2 * R_PI * ph);
    }
}
#ifdef SPLFM_REF
static int ph_adv(double *ph, double inc, uint32_t n)
{
    double x = *ph + inc * (double)n;
    int w = x >= 1;
    *ph = x - R_FLOOR(x);
    return w;
}
#else
static int ph_adv(uint32_t *ph, uint32_t inc, uint32_t n)   /* (a span is 128 frames at most: inc n < 2^32 to 2 kHz) */
{
    uint32_t o = *ph;
    *ph = o + inc * n;
    return *ph < o;
}
#endif
static real l2rnd(splfm_t *s)            /* -1..1, LFO 2's own numbers (LFO 1's S&H keeps its sequence) */
{
    uint32_t x = s->l2rng;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    s->l2rng = x;
    return (real)(x >> 8) * (real)(1.0f / 8388608.0f) - 1;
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
    s->side_pos = 0;
    s->side_on = 0;
}

static real maxr(real a, real b) { return a > b ? a : b; }

/* what a span shares across its voices */
typedef struct {
    real attack_inc, decay_coef, rel_coef, mod_decay_coef, sustain;
    real lfo_pitch, mod_pitch, ratio, ff, index, fb, gain, openv;
    int32_t fi, nu;
    real mul[SPLFM_MAX_UNISON], ug, pan[SPLFM_MAX_UNISON];   /* the copies' pitch ratios, level, place */
    int side;
    real sub, sub_mul, noise, n_color, n_track, mode_g;   /* the sub's level and pitch ratio; the noise's level, colour, tracking */
    int32_t sub_sq;
    int32_t warp;                        /* 0 off, 1 sync, 2/3 bend */
    int32_t ftype;                       /* the filter: SPLFM_FILTER_TYPE */
    real fc, kk, a1, a2, a3;             /* its cutoff (before key tracking), damping and the span's coefficients */
    real b1, b2, b3;                     /* LP24's first stage (no resonance: k = sqrt 2) */
    real fdrive, fdg, fdm, ktrack;       /* drive: its amount, gain and make-up; key tracking */
    int need_side;                       /* a voice writes the side this span */
    real wk;                             /* sync: the ratio; bend: the curve */
} span_t;

/* the modulation's span: the routes in use, the sources shared by the voices, and the bases the targets move from */
typedef struct {
    uint32_t nr;
    int32_t src[SPLFM_MOD_SLOTS + 2u], dest[SPLFM_MOD_SLOTS + 2u];   /* (MOD ENV's and LFO 2's own routes, the matrix's) */
    real amt[SPLFM_MOD_SLOTS + 2u];
    real lfo;                            /* LFO 1, -1..1 (before its own AMOUNT: the matrix has its own) */
    real att, dec, rel, sus;             /* the MOD ENV over the span: attack's rise, decay's and release's factor */
    real wt, fm, fc;                     /* WT POS, FM AMT and the cutoff with the LFO's own route, unclamped */
} modspan_t;

static void filter_coefs(real g, real k, real *a1, real *a2, real *a3);
static real clampr(real x, real lo, real hi) { return x < lo ? lo : x > hi ? hi : x; }

/* the voice's MOD ENV through the span (with its note: let go when the note is), its middle returned */
static real menv_step(splfm_voice_t *v, const modspan_t *m)
{
    real a = v->menv, b;
    if (v->stage == 0 || v->stage == 3) {
        b = a * m->rel;
    } else if (v->mstage == 1) {
        b = a + m->att;
        if (b >= 1) {
            b = 1;
            v->mstage = 2;
        }
    } else {
        b = m->sus + (a - m->sus) * m->dec;
    }
    FLUSH(b);
    if (bad(b))
        b = 0;
    v->menv = b;
    return (a + b) * K(0.5);
}

/* the span's fields a voice's modulation moves: kept, field by field (the core has no memcpy), and put back after it */
typedef struct {
    real mod_pitch, ff, index, fb, gain, fc, kk, a1, a2, a3, b1, b2, b3, wk, sub, noise;
    int32_t fi;
} vpart_t;
static void vp_swap(vpart_t *d, span_t *c, int keep)   /* keep: span -> d; else d -> span */
{
#define VP(f) do { if (keep) d->f = c->f; else c->f = d->f; } while (0)
    VP(mod_pitch); VP(ff); VP(index); VP(fb); VP(gain); VP(fc); VP(kk); VP(a1); VP(a2); VP(a3);
    VP(b1); VP(b2); VP(b3); VP(wk); VP(sub); VP(noise); VP(fi);
#undef VP
}

/* the voice's targets moved, in the span itself (its fields kept in sv first): 0 when nothing moves them (the span
 * untouched, so the voice sounds as it does without the matrix, to the bit) */
static int mod_voice(const splfm_t *s, span_t *o, const modspan_t *m, real me, real l2, vpart_t *sv)
{
    real mo[SPLFM_NMT] = {0};
    uint32_t i;
    int any = 0;
    for (i = 0; i < m->nr; i++)
        mo[m->dest[i]] += (m->src[i] == 1 ? me : m->src[i] == 2 ? m->lfo : l2) * m->amt[i];
    for (i = 0; i < SPLFM_NMT; i++)
        any |= mo[i] != 0;
    if (!any)
        return 0;
    vp_swap(sv, o, 1);
    o->mod_pitch = mo[SPLFM_MT_PITCH] * 24;
    if (mo[SPLFM_MT_WT_POS] != 0) {
        real wt = clampr(m->wt + mo[SPLFM_MT_WT_POS], 0, 1) * (real)(FRAMES - 1u);
        o->fi = (int32_t)R_FLOOR(wt);
        if (o->fi > (int32_t)FRAMES - 2)
            o->fi = (int32_t)FRAMES - 2;
        o->ff = wt - o->fi;
    }
    if (mo[SPLFM_MT_FM_AMT] != 0)
        o->index = maxr(0, m->fm + mo[SPLFM_MT_FM_AMT]) * K(3.2);
    if (mo[SPLFM_MT_FM_FB] != 0)
        o->fb = clampr(s->s_fb + mo[SPLFM_MT_FM_FB], 0, 1) * K(1.2);
    if (mo[SPLFM_MT_CUTOFF] != 0 || mo[SPLFM_MT_RES] != 0) {
        real sr = s->sr, fc = clampr(m->fc * R_EXP2(mo[SPLFM_MT_CUTOFF] * 7), 30, sr * K(0.45)), g = R_TAN(R_PI * fc / sr);
        o->fc = fc;
        o->kk = 2 - K(1.9) * clampr(s->s_res + mo[SPLFM_MT_RES], 0, 1);
        filter_coefs(g, o->kk, &o->a1, &o->a2, &o->a3);
        if (o->ftype == 1)
            filter_coefs(g, K(1.41421356), &o->b1, &o->b2, &o->b3);
    }
    if (mo[SPLFM_MT_LEVEL] != 0)
        o->gain = sv->gain * clampr(1 + mo[SPLFM_MT_LEVEL], 0, 2);
    if (mo[SPLFM_MT_WARP] != 0 && o->warp) {
        real w = clampr((real)s->p[SPLFM_WARP_AMT] + mo[SPLFM_MT_WARP], 0, 1);
        o->wk = o->warp == 3 ? 1 / (1 + w * 7) : 1 + w * 7;
    }
    if (mo[SPLFM_MT_SUB] != 0)
        o->sub = clampr(sv->sub + mo[SPLFM_MT_SUB], 0, 1);
    if (mo[SPLFM_MT_NOISE] != 0)
        o->noise = clampr(sv->noise + mo[SPLFM_MT_NOISE], 0, 1);
    return 1;
}

/* the unison copies: places t in [-1, 1], the centre first (copy 0 is the website's voice), then outwards */
static void unison(splfm_t *s, span_t *c)
{
    static const float UG[SPLFM_MAX_UNISON + 1u] = {1, 1, 0.70710678f, 0.57735027f, 0.5f, 0.44721360f, 0.40824829f, 0.37796447f};
    int32_t nu = iround(s->p[SPLFM_UNISON]), mode = mode_of(s), u;
    real cents = (real)s->p[SPLFM_DETUNE] * 50, spread = (real)s->p[SPLFM_SPREAD];
    nu = nu < 1 ? 1 : nu > (int32_t)SPLFM_MAX_UNISON ? (int32_t)SPLFM_MAX_UNISON : nu;
    if (mode == 2)
        nu = 1;
    else if (mode == 1 && nu > (int32_t)s->uni_cap)
        nu = s->uni_cap > 0u ? (int32_t)s->uni_cap : 1;
    c->nu = nu;
    c->ug = UG[nu];
    for (u = 0; u < nu; u++) {
        /* 0, then -1 / +1 for an even count; 0, +a, -a, +2a, ... for an odd one */
        real t;
        if (nu == 1)
            t = 0;
        else if (nu & 1) {
            int32_t k = (u + 1) / 2;
            t = (real)k / (real)((nu - 1) / 2) * ((u & 1) ? 1 : -1);
        } else {
            int32_t k = u / 2;           /* pairs at +-(2k+1)/(nu-1) */
            t = (real)(2 * k + 1) / (real)(nu - 1) * ((u & 1) ? 1 : -1);
        }
        c->mul[u] = u == 0 && nu == 1 ? 1 : R_EXP2(t * cents / 1200);
        c->pan[u] = t * spread;
    }
    c->side = nu > 1 && spread > 0;
}

/* PolyBLEP: a square's steps smoothed over one sample each side (t the phase, dt the step, both in cycles) */
static real blep(real t, real dt)
{
    if (t < dt) {
        t /= dt;
        return t + t - t * t - 1;
    }
    if (t > 1 - dt) {
        t = (t - 1) / dt;
        return t * t + t + t + 1;
    }
    return 0;
}

/* a voice's sub oscillator and noise: their settings for a span, then a sample at a time in voice_one's loop */
typedef struct {
    pinc_t sinc;
    real dt, sub_g, n_g, a, comp;
    int on;
} subn_t;

static void subn_begin(const splfm_t *s, const splfm_voice_t *v, const span_t *c, real f, subn_t *q)
{
    const real sr = s->sr;
    q->on = c->sub > 0 || c->noise > 0;
    if (!q->on)
        return;
    q->sinc = PINC(f * c->sub_mul / sr);
    q->dt = f * c->sub_mul / sr;
    q->sub_g = c->sub * c->mode_g * v->vel * K(0.55) * K(0.8);   /* (their own levels: not the carrier's LEVEL) */
    /* the noise's knob squared (its low half subtle: 25 % is -24 dB), and full at -6 dB from the first try's: noise
     * through the drive is louder than its level (the drive lifts what is quiet) */
    q->n_g = c->noise * c->noise * c->mode_g * v->vel * K(0.55) * K(0.25);
    q->a = 0;
    q->comp = 1;
    if (c->noise > 0) {                  /* the noise's low-pass: 18 kHz (white) down to 200 Hz, and towards the note */
        real fc = 18000 * R_EXP2(-c->n_color * K(6.49));   /* (2^-6.49: 18000 -> 200) */
        fc *= R_EXP2(c->n_track * R_LOG2F(f / K(261.6)));
        fc = fc < 40 ? 40 : fc > sr * K(0.45) ? sr * K(0.45) : fc;
        q->a = 1 - R_EXP(-2 * R_PI * fc / sr);
        q->comp = q->a > K(0.999) ? 1 : R_SQRT((2 - q->a) / q->a);   /* its level kept (a one-pole's noise power: a / (2 - a)) */
        if (q->comp > 6)
            q->comp = 6;
    }
}

static real subn_sample(const splfm_t *s, splfm_voice_t *v, const span_t *c, const subn_t *q)
{
    real x = 0;
    if (c->sub > 0) {
        real ph = PH(v->sub_phase), y;
        if (c->sub_sq) {
            y = (ph < K(0.5) ? 1 : -1) + blep(ph, q->dt) - blep(ph + K(0.5) - R_FLOOR(ph + K(0.5)), q->dt);
        } else {                         /* the engine's own sine */
            real pos = ph * SIZE, fr;
            int32_t j = (int32_t)pos;
            if (j >= (int32_t)SIZE)
                j = (int32_t)SIZE - 1;
            fr = pos - j;
            y = (s->sine[j] + (s->sine[j + 1] - s->sine[j]) * fr) * WT_SCALE;
        }
        x += y * q->sub_g;
        ph_step(&v->sub_phase, q->sinc);
    }
    if (c->noise > 0) {
        uint32_t r = v->nrng;
        r ^= r << 13;
        r ^= r >> 17;
        r ^= r << 5;
        v->nrng = r;
        v->noise_lp += ((real)(int32_t)r * K(4.656612873e-10) - v->noise_lp) * q->a;   /* white in [-1, 1) */
        FLUSH(v->noise_lp);
        x += v->noise_lp * q->comp * q->n_g;
    }
    return x;
}

/* one voice into mid (and side), += (or = for the first) */
static void filter_coefs(real g, real k, real *a1, real *a2, real *a3)
{
    *a1 = 1 / (1 + g * (g + k));
    *a2 = g * *a1;
    *a3 = g * *a2;
}

/* drive into the filter: a soft clip (x (27 + x^2) / (27 + 9 x^2), tanh-like to |x| 3, then 1) */
static real sat(real x)
{
    if (x > 3)
        return 1;
    if (x < -3)
        return -1;
    return x * (27 + x * x) / (27 + 9 * x * x);
}

/* the voice's filter on n samples in place, its two stages' states st[0..3]: 1 if they went non-finite. The drive and
 * LP24's first stage run as passes of their own, and each type has its own loop: no branches a sample */
#define SVF_LOOP(OUT)                                       \
    for (i = 0; i < n; i++) {                               \
        real in = x[i], v3, v1, v2;                         \
        v3 = in - s1;                                       \
        v1 = a1 * s0 + a2 * v3;                             \
        v2 = s1 + a2 * s0 + a3 * v3;                        \
        s0 = 2 * v1 - s0;                                   \
        s1 = 2 * v2 - s1;                                   \
        FLUSH(s0);                                          \
        FLUSH(s1);                                          \
        x[i] = (float)(OUT);                                \
    }
static int vfilter(float *x, uint32_t n, real *st, const span_t *c, real a1, real a2, real a3)
{
    uint32_t i;
    real kk = c->kk, s0 = st[0], s1 = st[1];
    if (c->fdrive > 0) {
        real g = c->fdg, m = c->fdm;
        for (i = 0; i < n; i++)
            x[i] = (float)(sat(x[i] * g) * m);
    }
    if (c->ftype == 1) {                 /* LP24: a plain stage first */
        real b1 = c->b1, b2 = c->b2, b3 = c->b3, s2 = st[2], s3 = st[3];
        for (i = 0; i < n; i++) {
            real w3 = x[i] - s3, w1 = b1 * s2 + b2 * w3, w2 = s3 + b2 * s2 + b3 * w3;
            s2 = 2 * w1 - s2;
            s3 = 2 * w2 - s3;
            FLUSH(s2);
            FLUSH(s3);
            x[i] = (float)w2;
        }
        st[2] = s2;
        st[3] = s3;
    }
    switch (c->ftype) {
    case 2: SVF_LOOP(kk * v1) break;                /* BP, its peak at 1 */
    case 3: SVF_LOOP(in - kk * v1 - v2) break;      /* HP */
    case 4: SVF_LOOP(in - kk * v1) break;           /* NOTCH */
    default: SVF_LOOP(v2) break;                    /* LP12 (the website's), LP24 */
    }
    st[0] = s0;
    st[1] = s1;
    if (bad(st[0]) || bad(st[1]) || bad(st[2]) || bad(st[3])) {
        st[0] = st[1] = st[2] = st[3] = 0;
        return 1;
    }
    return 0;
}
#undef SVF_LOOP

static void voice_one(splfm_t *s, splfm_voice_t *v, const span_t *c, float *mid, float *side, uint32_t n, int first)
{
    float vm[SPLFM_BLOCK], vs[SPLFM_BLOCK];
    real *pmv = s->scr_pm, *envv = s->scr_env;
#ifdef SPLFM_REF
    real am[SPLFM_BLOCK], as[SPLFM_BLOCK];   /* (the reference's sums in double, as a sample at a time) */
#else
    float *am = vm, *as = vs;
#endif
    real a1 = c->a1, a2 = c->a2, a3 = c->a3;
    const real sr = s->sr;
    const float *p = s->p;
    uint32_t i;
    int32_t mip, u;
    real semis, target, f, gain;
    pinc_t inc[SPLFM_MAX_UNISON], mod_inc;
    const splfm_wt_t *tA, *tB;
    subn_t sn;
    semis = (real)(v->note - 69) + (real)p[SPLFM_SEMI] + (real)p[SPLFM_OCTAVE] * 12 + s->s_fine / 100 + (real)s->bend +
            c->lfo_pitch + c->mod_pitch + v->gsemi;
    target = 440 * R_EXP2(semis / 12);
    v->freq += (target - v->freq) * K(0.5);
    f = v->freq;
    for (u = 0; u < c->nu; u++)
        inc[u] = PINC(f * c->mul[u] / sr);
    mod_inc = PINC(f * c->ratio / sr);
    {                                    /* (sync's restarts raise the harmonics: a smaller level) */
        real fm_ = c->warp == 1 ? f * c->wk : f;
        mip = fm_ < 220 ? 0 : fm_ < 900 ? 1 : 2;
    }
    tA = s->wt + ((uint32_t)mip * FRAMES + (uint32_t)c->fi) * STRIDE;
    tB = tA + STRIDE;
    gain = c->gain * v->vel * K(0.55) * WT_SCALE * c->ug;   /* (the int16 tables' scale folded in) */
    subn_begin(s, v, c, f, &sn);         /* the sub and the noise (none when off: MONO as the website) */

    /* the envelopes and the modulator, a sample at a time (one a note: its copies share them) */
    for (i = 0; i < n; i++) {
        real mod, idx;
        if (v->stage == 1) {
            v->env += c->attack_inc;
            if (v->env >= 1) {
                v->env = 1;
                v->stage = 2;
            }
        } else if (v->stage == 2) {
            v->env = c->sustain + (v->env - c->sustain) * c->decay_coef;
        } else if (v->stage == 3) {
            v->env *= c->rel_coef;
            if (v->env < K(1e-5)) {
                v->env = 0;
                v->stage = 0;
            }
        }
        v->mod_env *= v->stage == 3 ? c->rel_coef : c->mod_decay_coef;
        FLUSH(v->env);
        FLUSH(v->mod_env);
        envv[i] = v->env;
        /* the modulator: a sine with self-feedback */
        mod = R_SIN(2 * R_PI * PH(v->mod_phase) + c->fb * v->mod_prev);
        v->mod_prev = mod;
        idx = c->index * (1 - c->openv + c->openv * v->mod_env);
        pmv[i] = mod * idx * K(0.16);
        ph_step(&v->mod_phase, mod_inc);
    }

    /* the carrier's copies, each through the span in turn (its warp and the spread chosen once a copy, not a sample):
     * the phase-modulated wavetable, between frames and samples. The sums run in the same order as a sample at a
     * time, so the sound is the same to the bit. (The index's one unsigned test: a tiny negative phase can round to
     * 1.0, Sprint 3e, and a non-finite one lands anywhere) */
#define COPY_LOOP(WARP)                                                         \
    for (i = 0; i < n; i++) {                                                   \
        real ph = PH(ph_), pos, fr, va, vb, x;                                  \
        int32_t j;                                                              \
        WARP                                                                    \
        ph += pmv[i];                                                           \
        ph -= R_FLOOR(ph);                                                      \
        pos = ph * SIZE;                                                        \
        j = (int32_t)pos;                                                       \
        if ((uint32_t)j >= SIZE)                                                \
            j = j < 0 ? 0 : (int32_t)SIZE - 1;                                  \
        fr = pos - j;                                                           \
        va = tA[j] + (tA[j + 1] - tA[j]) * fr;                                  \
        vb = tB[j] + (tB[j + 1] - tB[j]) * fr;                                  \
        x = (va + (vb - va) * ff) * envv[i] * gain;                             \
        if (u == 0)                                                             \
            am[i] = x;                                                          \
        else                                                                    \
            am[i] += x;                                                         \
        if (spr)                                                                \
            as[i] += x * pan;                                                   \
        ph_step(&ph_, iu);                                                      \
    }
    if (c->side)
        for (i = 0; i < n; i++)
            as[i] = 0;
    for (u = 0; u < c->nu; u++) {
        pinc_t ph_ = v->phase[u], iu = inc[u];
        const real ff = c->ff, pan = c->pan[u], wk = c->wk;
        const int spr = c->side;
        if (c->warp == 1) {
            COPY_LOOP(ph *= wk; ph -= (real)(int32_t)ph;)  /* sync: restarts wk times a cycle (ph >= 0: truncation is its floor) */
        } else if (c->warp) {
            COPY_LOOP(ph = ph / (ph + (1 - ph) * wk);)     /* bend: p / (p + (1 - p) k) */
        } else {
            COPY_LOOP(;)
        }
        v->phase[u] = ph_;
    }
#undef COPY_LOOP
    if (sn.on)
        for (i = 0; i < n; i++)
            am[i] += subn_sample(s, v, c, &sn) * envv[i];
#ifdef SPLFM_REF
    for (i = 0; i < n; i++) {
        vm[i] = (float)am[i];
        if (c->side)
            vs[i] = (float)as[i];
    }
#endif
    if (c->ktrack > 0) {                 /* the cutoff follows the note (C4 the centre) */
        real fc = c->fc * R_EXP2(c->ktrack * R_LOG2F(f / K(261.63)));
        fc = fc < 30 ? 30 : fc > sr * K(0.45) ? sr * K(0.45) : fc;
        filter_coefs(R_TAN(R_PI * fc / sr), c->kk, &a1, &a2, &a3);
    }
    if (vfilter(vm, n, v->f, c, a1, a2, a3))
        for (i = 0; i < n; i++)
            vm[i] = 0;
    for (i = 0; i < n; i++)
        mid[i] = first ? vm[i] : mid[i] + vm[i];
    if (c->need_side && (c->side || v->fs[0] != 0 || v->fs[1] != 0 || v->fs[2] != 0 || v->fs[3] != 0)) {
        if (!c->side)                    /* (the spread stopped: its filter rings out) */
            for (i = 0; i < n; i++)
                vs[i] = 0;
        if (!vfilter(vs, n, v->fs, c, a1, a2, a3))
            for (i = 0; i < n; i++)
                side[i] += vs[i];
    }
    if (bad(v->noise_lp))
        v->noise_lp = 0;
    if (bad(v->mod_prev) || bad(v->freq)) {   /* the safety net: a non-finite value never latches it silent */
        v->mod_prev = 0;
        v->freq = 440 * R_EXP2((real)(v->note - 69) / 12);
    }
}

void splfm_voice_render(splfm_t *s, float *out, uint32_t n)   /* render(): one span */
{
    const real sr = s->sr;
    const float *p = s->p;
    uint32_t i, k;
    int32_t dest, shape, ri, first = 1;
    real lfo_now, lfo_raw, fc, wt, l2_g, gdec;
    uint32_t von = 0;                    /* the voices sounding (the screens' view) */
    pinc_t lfo_inc, l2_inc;
    int32_t l2_shape, l2_freemode;
    span_t c;
    modspan_t m;
    float *side;
    if (!n)
        return;
    if (n > SPLFM_BLOCK) {               /* (the voices' buffers hold a block: longer spans in pieces) */
        while (n) {
            uint32_t m = n < SPLFM_BLOCK ? n : SPLFM_BLOCK;
            splfm_voice_render(s, out, m);
            out += m;
            n -= m;
        }
        return;
    }
    if (s->side_pos + n > SPLFM_BLOCK)   /* (more than a block between splfm_voice_begin calls: no side) */
        s->side_pos = 0, s->side_on = 0;
    side = s->side + s->side_pos;
    for (k = 0; k < SPLFM_MAX_VOICES && idle(&s->v[k]); k++)
        ;
    if (k == SPLFM_MAX_VOICES) {         /* all quiet */
        s->viz.on = 0;
        for (i = 0; i < n; i++)
            out[i] = 0;
        if (s->side_on)
            for (i = 0; i < n; i++)
                side[i] = 0;
        s->side_pos += n;
#ifdef SPLFM_REF
        s->lfo_phase += (real)lfo_hz(s, SPLFM_LFO_RATE, SPLFM_LFO_SYNC) * (real)n / sr;   /* the LFO runs on: in phase between notes */
        s->lfo_phase -= R_FLOOR(s->lfo_phase);
#else
        s->lfo_phase += PINC(lfo_hz(s, SPLFM_LFO_RATE, SPLFM_LFO_SYNC) / sr) * n;   /* (n x the per-sample step: as the loop below) */
#endif
        if (ph_adv(&s->l2_phase, PINC((real)lfo_hz(s, SPLFM_LFO2_RATE, SPLFM_LFO2_SYNC) / sr), n))   /* (LFO 2 FREE too) */
            s->l2_sh = l2rnd(s);
        return;
    }
    dest = (int32_t)p[SPLFM_LFO_DEST];
    shape = (int32_t)p[SPLFM_LFO_SHAPE];
    ri = iround(p[SPLFM_RATIO]);
    c.ratio = RATIOS[ri < 0 ? 0 : ri > 9 ? 9 : ri];
    c.attack_inc = 1 / maxr(1, (real)p[SPLFM_ATTACK] * sr);
    c.decay_coef = R_EXP(-4 / maxr(1, (real)p[SPLFM_DECAY] * sr));
    c.rel_coef = R_EXP(-4 / maxr(1, (real)p[SPLFM_RELEASE] * sr));
    c.mod_decay_coef = R_EXP(-4 / maxr(1, (real)p[SPLFM_DECAY] * K(0.6) * sr));
    c.sustain = p[SPLFM_SUSTAIN];
    lfo_inc = PINC((real)lfo_hz(s, SPLFM_LFO_RATE, SPLFM_LFO_SYNC) / sr);

    /* block-rate modulation */
    lfo_raw = lfo(s, shape);
    lfo_now = lfo_raw * s->s_lfoamt;
    c.lfo_pitch = dest == 1 ? lfo_now * 2 : 0;
    c.mod_pitch = 0;

    /* the filter's coefficients, once a span */
    fc = s->s_cutoff * (dest == 3 ? R_EXP2(lfo_now * K(2.5)) : 1);
    m.fc = fc;
    fc = fc < 30 ? 30 : fc > sr * K(0.45) ? sr * K(0.45) : fc;
    c.fc = fc;
    c.kk = 2 - K(1.9) * s->s_res;
    filter_coefs(R_TAN(R_PI * fc / sr), c.kk, &c.a1, &c.a2, &c.a3);
    c.ftype = iround(p[SPLFM_FILTER_TYPE]);
    if (c.ftype < 0 || c.ftype > 4)
        c.ftype = 0;
    if (c.ftype == 1)
        filter_coefs(R_TAN(R_PI * fc / sr), K(1.41421356), &c.b1, &c.b2, &c.b3);
    c.fdrive = p[SPLFM_FILTER_DRIVE];
    c.fdg = 1 + c.fdrive * 7;            /* up to 18 dB into the clip */
    c.fdm = R_SQRT(R_SQRT(c.fdg)) / c.fdg;   /* back out, all but 4.5 dB of it: the drive is heard, not a jump */
    c.ktrack = p[SPLFM_KEY_TRACK];

    wt = s->s_wt + (dest == 0 ? lfo_now * K(0.5) : 0);
    m.wt = wt;
    wt = (wt < 0 ? 0 : wt > 1 ? 1 : wt) * (real)(FRAMES - 1u);
    c.fi = (int32_t)R_FLOOR(wt);
    if (c.fi > (int32_t)FRAMES - 2)
        c.fi = (int32_t)FRAMES - 2;
    c.ff = wt - c.fi;
    m.fm = s->s_fm + (dest == 2 ? lfo_now * K(0.5) : 0);
    c.index = m.fm * K(3.2);
    c.fb = s->s_fb * K(1.2);
    c.openv = s->s_openv;
    /* the level: a chord's notes share the headroom (POLY -9 dB, ECO -12 dB a note; MONO as the website), so a full
     * chord at full velocity peaks about where one MONO note does (the FM-1's speaker distorts near full scale) */
    c.mode_g = mode_of(s) == 2 ? K(0.25) : mode_of(s) == 1 ? K(0.35) : 1;
    c.gain = s->s_level * c.mode_g;
    unison(s, &c);
    c.sub = p[SPLFM_SUB_LEVEL];
    c.sub_mul = iround(p[SPLFM_SUB_OCT]) <= -2 ? K(0.25) : K(0.5);
    c.sub_sq = iround(p[SPLFM_SUB_SHAPE]) == 1;
    c.noise = p[SPLFM_NOISE_LEVEL];
    c.n_color = p[SPLFM_NOISE_COLOR];
    c.n_track = p[SPLFM_NOISE_TRACK];
    c.warp = iround(p[SPLFM_WARP]);
    if (c.warp < 0 || c.warp > 3)
        c.warp = 0;
    c.wk = c.warp == 1 ? 1 + (real)p[SPLFM_WARP_AMT] * 7          /* sync: the carrier restarts up to 8x a cycle */
         : c.warp == 2 ? 1 + (real)p[SPLFM_WARP_AMT] * 7          /* bend+: the cycle's start stretched */
         : 1 / (1 + (real)p[SPLFM_WARP_AMT] * 7);                 /* bend-: its end */
    c.need_side = c.side;                /* (or a voice's side filter still ringing) */
    for (k = 0; k < SPLFM_MAX_VOICES && !c.need_side; k++) {
        const real *fs = s->v[k].fs;
        c.need_side = fs[0] != 0 || fs[1] != 0 || fs[2] != 0 || fs[3] != 0;
    }
    if (c.need_side)
        for (i = 0; i < n; i++)
            side[i] = 0;

    /* the modulation: the routes in use (an amount, a source), the MOD ENV's rates over this span */
    m.nr = 0;
    m.lfo = lfo_raw;
    for (k = 0; k <= SPLFM_MOD_SLOTS + 1u; k++) {
        int32_t src = k == 0 ? 1 : k == 1 ? 3 : iround(p[SPLFM_MOD_SRC(k - 2u)]);
        int32_t dst = iround(p[k == 0 ? SPLFM_MENV_DEST : k == 1 ? SPLFM_LFO2_DEST : SPLFM_MOD_DEST(k - 2u)]);
        real amt = p[k == 0 ? SPLFM_MENV_AMT : k == 1 ? SPLFM_LFO2_AMT : SPLFM_MOD_AMT(k - 2u)];
        if (src >= 1 && src <= 3 && dst >= 0 && dst < (int32_t)SPLFM_NMT && amt != 0) {
            m.src[m.nr] = src;
            m.dest[m.nr] = dst;
            m.amt[m.nr] = amt;
            m.nr++;
        }
    }
    m.att = (real)n / maxr(1, (real)p[SPLFM_MENV_ATTACK] * sr);
    m.dec = R_EXP(-4 * (real)n / maxr(1, (real)p[SPLFM_MENV_DECAY] * sr));
    m.rel = R_EXP(-4 * (real)n / maxr(1, (real)p[SPLFM_MENV_RELEASE] * sr));
    m.sus = p[SPLFM_MENV_SUSTAIN];
    gdec = R_EXP(-4 * (real)n / maxr(1, (real)p[SPLFM_GLIDE_TIME] * sr));
    l2_shape = iround(p[SPLFM_LFO2_SHAPE]);
    l2_freemode = iround(p[SPLFM_LFO2_MODE]) == 1;   /* FREE: one LFO 2 for all */
    l2_inc = PINC((real)lfo_hz(s, SPLFM_LFO2_RATE, SPLFM_LFO2_SYNC) / sr);
    l2_g = lfo2_at(PH(s->l2_phase), l2_shape, s->l2_sh);

    for (k = 0; k < SPLFM_MAX_VOICES; k++)
        if (!idle(&s->v[k])) {
            splfm_voice_t *v = &s->v[k];
            real me = menv_step(v, &m), l2 = l2_g;
            vpart_t sv = {0};          /* (filled before use: the compiler cannot see it) */
            int moved;
            if (!l2_freemode) {          /* RETRIG: the note's own LFO 2, from its note-on */
                l2 = lfo2_at(PH(v->l2_phase), l2_shape, v->l2_sh);
                if (ph_adv(&v->l2_phase, l2_inc, n))
                    v->l2_sh = l2rnd(s);
            }
            moved = m.nr && mod_voice(s, &c, &m, me, l2, &sv);
            voice_one(s, v, &c, out, side, n, first);
            if (!idle(v))
                von |= 1u << k;          /* end-of-span state, not a voice that already ended */
            s->viz.wt[k] = (float)(((real)c.fi + c.ff) / (real)(FRAMES - 1u));
            s->viz.index[k] = (float)(c.index * (1 - c.openv + c.openv * v->mod_env));
            s->viz.wk[k] = (float)c.wk;
            s->viz.fb[k] = (float)c.fb;
            s->viz.warp[k] = c.warp;
            /* Use the frequency actually rendered, not the last pitch or UI wall clock. */
            if (s->viz.age[k] != v->age) {
                s->viz.age[k] = v->age;
                s->viz.guide[k] = 0.0f;
            }
            {
                float guide = s->viz.guide[k] + (float)v->freq * (float)n / (s->sr * 256.0f);
                s->viz.guide[k] = guide - (float)(uint32_t)guide;
            }
            {
                real fm_ = c.warp == 1 ? v->freq * c.wk : v->freq;
                s->viz.mip[k] = fm_ < 220 ? 0 : fm_ < 900 ? 1 : 2;
            }
            if (moved)
                vp_swap(&sv, &c, 0);
            if (v->gsemi != 0) {         /* the glide on its way */
                v->gsemi *= gdec;
                if (v->gsemi < K(1e-4) && v->gsemi > -K(1e-4))
                    v->gsemi = 0;
            }
            first = 0;
        }
    s->viz.on = von;
    {                                    /* a table change: down 5 ms, wait for the host's build, back up 10 ms */
        int32_t want = iround(p[SPLFM_TABLE]);
        float dn = 1.0f / (0.005f * s->sr), up = 1.0f / (0.010f * s->sr), g = s->tfade;
        if (want != s->table_built || g < 1.0f) {
            for (i = 0; i < n; i++) {
                if (want != s->table_built) {
                    g -= dn;
                    if (g <= 0.0f) {
                        g = 0.0f;
                        if (s->table_need != want)
                            s->table_need = want;
                    }
                } else if (g < 1.0f) {
                    g += up;
                    if (g > 1.0f)
                        g = 1.0f;
                }
                out[i] *= g;
                if (c.side)
                    side[i] *= g;
            }
            s->tfade = g;
        }
    }
    /* the side (the copies' stereo spread, filtered with each voice) */
    if (c.need_side) {
        if (!s->side_on)                 /* the block's earlier spans had none */
            for (i = 0; i < s->side_pos; i++)
                s->side[i] = 0;
        s->side_on = 1;
    } else if (s->side_on) {
        for (i = 0; i < n; i++)
            side[i] = 0;
    }
    s->side_pos += n;

    for (i = 0; i < n; i++)              /* the LFO, a sample at a time (a new cycle: a new S&H value) */
        if (ph_step(&s->lfo_phase, lfo_inc))
            s->sh = rnd(s) * 2 - 1;
    if (ph_adv(&s->l2_phase, l2_inc, n)) /* LFO 2 FREE: on through the span */
        s->l2_sh = l2rnd(s);
}

/* The device snapshots this only while its audio generation is stable; WASM
 * calls it after the render quantum. No interpolation or display work in DSP. */
void splfm_viz_read(const splfm_t *s, splfm_viz_t *out)
{
    uint32_t k;
    out->on = s->viz.on;
    out->last = s->last;
    out->table = (uint32_t)s->table_built;
    out->lfo1 = (float)PH(s->lfo_phase);
    out->lfo2 = (float)PH(s->l2_phase);
    out->lfo1_rate = lfo_hz(s, SPLFM_LFO_RATE, SPLFM_LFO_SYNC);
    out->lfo2_rate = lfo_hz(s, SPLFM_LFO2_RATE, SPLFM_LFO2_SYNC);
    out->lfo1_value = (float)lfo2_at(PH(s->lfo_phase), iround(s->p[SPLFM_LFO_SHAPE]), s->sh);
    out->lfo2_value = (float)lfo2_at(PH(s->l2_phase), iround(s->p[SPLFM_LFO2_SHAPE]), s->l2_sh);
    for (k = 0; k < SPLFM_MAX_VOICES; k++) {
        const splfm_voice_t *v = &s->v[k];
        out->voice[k].age = v->age;
        out->voice[k].stage = v->stage;
        out->voice[k].mstage = v->mstage;
        out->voice[k].warp = s->viz.warp[k];
        out->voice[k].mip = s->viz.mip[k];
        out->voice[k].wt = s->viz.wt[k];
        out->voice[k].index = s->viz.index[k];
        out->voice[k].env = (float)v->env;
        out->voice[k].menv = (float)v->menv;
        out->voice[k].l2 = (float)PH(v->l2_phase);
        out->voice[k].l2_value = (float)lfo2_at(PH(v->l2_phase), iround(s->p[SPLFM_LFO2_SHAPE]), v->l2_sh);
        out->voice[k].freq = (float)v->freq;
        out->voice[k].wk = s->viz.wk[k];
        out->voice[k].fb = s->viz.fb[k];
        out->voice[k].guide = s->viz.guide[k];
        out->voice[k].carrier_phase = (float)PH(v->phase[0]);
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

/* ---- the reverb: Dattorro's plate (1997) at half the rate, its lines int16 (4x headroom) ----
 * 12 lines: 4 input diffusers, then the tank's two halves (a modulated allpass, a delay, an allpass, a delay), each
 * fed back into the other. Lengths are Dattorro's at 29761 Hz, scaled to the half rate */
static const uint16_t RV_LEN[12] = {142, 107, 379, 277, 672, 4453, 1800, 3720, 908, 4217, 2656, 3163};
static const uint16_t RV_TAP[14] = {266, 2974, 1913, 1996, 1990, 187, 1066, 353, 3627, 1228, 2673, 2111, 335, 121};
#define RV_EXC 12u                       /* the modulated allpasses' swing, in samples (each way) */
void splfm_reverb_mem(splfm_t *s, int16_t *buf, uint32_t len)
{
    uint32_t i, off = 0;
    float sc = s->sr * 0.5f / 29761.0f;
    s->rv = 0;
    s->rv_sc = sc;
    for (i = 0; i < 12u; i++) {
        uint32_t nl = (uint32_t)((float)RV_LEN[i] * sc + 0.5f) + (i == 4u || i == 8u ? RV_EXC + 2u : 1u);
        s->rv_off[i] = off;
        s->rv_n[i] = nl;
        s->rv_pos[i] = 0;
        off += nl;
    }
    for (i = 0; i < 14u; i++)            /* Dattorro's output taps, at this rate */
        s->rv_tp[i] = (uint32_t)((float)RV_TAP[i] * sc + 0.5f);
    if (!buf || off > len)               /* (too little room: no reverb) */
        return;
    for (i = 0; i < off; i++)
        buf[i] = 0;
    s->rv = buf;
    s->rv_len = off;
    s->rv_on = 0;
}
static float rv_get(const splfm_t *s, uint32_t k, uint32_t d)   /* line k, d samples ago (1..n-1) */
{
    uint32_t n = s->rv_n[k], p = s->rv_pos[k];
    return (float)s->rv[s->rv_off[k] + (p >= d ? p - d : p + n - d)] * (1.0f / DL_SCALE);
}
static float rv_getf(const splfm_t *s, uint32_t k, float d)     /* (between samples) */
{
    uint32_t i = (uint32_t)d;
    float a = rv_get(s, k, i), b = rv_get(s, k, i + 1u);
    return a + (b - a) * (d - (float)i);
}
static void rv_put(splfm_t *s, uint32_t k, float v)               /* write, and step on */
{
    s->rv[s->rv_off[k] + s->rv_pos[k]] = dl_word(v);
    s->rv_pos[k] = s->rv_pos[k] + 1u < s->rv_n[k] ? s->rv_pos[k] + 1u : 0u;
}
static float rv_ap(splfm_t *s, uint32_t k, float x, float g)     /* an allpass: its line as long as it is */
{
    float z = rv_get(s, k, s->rv_n[k] - 1u), w = x - g * z;
    rv_put(s, k, w);
    return z + g * w;
}
/* one half-rate step: the input in, the two outputs */
static void rv_step(splfm_t *s, float in, float decay, float *ol, float *or_)
{
    float x, a, b, d, sc = s->rv_sc;
    const float damp = 0.35f;
    x = rv_ap(s, 0, in, 0.75f);
    x = rv_ap(s, 1, x, 0.75f);
    x = rv_ap(s, 2, x, 0.625f);
    x = rv_ap(s, 3, x, 0.625f);
    s->rv_mph += 1.0f / (0.9f * s->sr * 0.5f);   /* the allpasses' drift: ~1 Hz, a triangle */
    if (s->rv_mph >= 1.0f)
        s->rv_mph -= 1.0f;
    d = (s->rv_mph < 0.5f ? s->rv_mph * 4.0f - 1.0f : 3.0f - s->rv_mph * 4.0f) * (float)RV_EXC;
    /* the left half: fed from the right's end */
    a = x + decay * s->rv_t2;
    {
        float z = rv_getf(s, 4, (float)RV_LEN[4] * sc + d), w = a + 0.7f * z;
        rv_put(s, 4, w);
        a = z - 0.7f * w;
    }
    b = rv_get(s, 5, s->rv_n[5] - 1u);
    rv_put(s, 5, a);
    s->rv_lp1 += (1.0f - damp) * (b - s->rv_lp1);
    a = rv_ap(s, 6, s->rv_lp1 * decay, 0.5f);
    s->rv_t1 = rv_get(s, 7, s->rv_n[7] - 1u);
    rv_put(s, 7, a);
    /* the right half: from the left's end */
    a = x + decay * s->rv_t1;
    {
        float z = rv_getf(s, 8, (float)RV_LEN[8] * sc - d), w = a + 0.7f * z;
        rv_put(s, 8, w);
        a = z - 0.7f * w;
    }
    b = rv_get(s, 9, s->rv_n[9] - 1u);
    rv_put(s, 9, a);
    s->rv_lp2 += (1.0f - damp) * (b - s->rv_lp2);
    a = rv_ap(s, 10, s->rv_lp2 * decay, 0.5f);
    s->rv_t2 = rv_get(s, 11, s->rv_n[11] - 1u);
    rv_put(s, 11, a);
    FLUSH(s->rv_lp1);
    FLUSH(s->rv_lp2);
    FLUSH(s->rv_t1);
    FLUSH(s->rv_t2);
    /* the outputs: Dattorro's taps */
    {
        const uint32_t *t = s->rv_tp;
        *ol = 0.6f * (rv_get(s, 9, t[0]) + rv_get(s, 9, t[1]) - rv_get(s, 10, t[2]) + rv_get(s, 11, t[3]) -
                      rv_get(s, 5, t[4]) - rv_get(s, 6, t[5]) - rv_get(s, 7, t[6]));
        *or_ = 0.6f * (rv_get(s, 5, t[7]) + rv_get(s, 5, t[8]) - rv_get(s, 6, t[9]) + rv_get(s, 7, t[10]) -
                       rv_get(s, 9, t[11]) - rv_get(s, 10, t[12]) - rv_get(s, 11, t[13]));
    }
}
static void rv_clear(splfm_t *s)
{
    uint32_t i;
    for (i = 0; i < s->rv_len; i++)
        s->rv[i] = 0;
    s->rv_lp1 = s->rv_lp2 = s->rv_t1 = s->rv_t2 = s->rv_in = 0;
    s->rv_ol = s->rv_or = s->rv_pl = s->rv_pr = 0;
    s->rv_half = 0;
}

/* chorus, reverb and OTT on the block (after the website's fx: skipped when all three are off and settled) */
static void fx_more(splfm_t *s, float *l, float *r, uint32_t n)
{
    uint32_t i;
    float cg = (float)(1 - R_EXP((real)(-1.0f / (0.02f * s->sr))));
    float t_rv = s->p[SPLFM_REVERB_MIX], t_ott = s->p[SPLFM_OTT];
    float decay = 0.25f + 0.62f * s->p[SPLFM_REVERB_SIZE];   /* (about 1 to 8 s) */
    if (!s->rv)
        t_rv = 0;
    if (t_rv == 0 && s->g_rv == 0 && t_ott == 0 && s->g_ott == 0) {
        s->rv_on = 0;
        return;
    }
    if (s->g_ott == 0 && t_ott > 0)      /* OTT wakes: its gains from the first sample */
        s->ott_n = 0;
    if ((t_rv > 0 || s->g_rv > 0) && !s->rv_on) {   /* the reverb wakes: from silence (its old tail gone) */
        rv_clear(s);
        s->rv_on = 1;
    }
    for (i = 0; i < n; i++) {
        float xl = l[i], xr = r[i];
        glide(&s->g_rv, t_rv, cg);
        glide(&s->g_ott, t_ott, cg);
        if (t_rv == 0 && s->g_rv < 1e-4f)   /* (faded out: off, below -80 dB) */
            s->g_rv = 0;
        if (t_ott == 0 && s->g_ott < 1e-4f)
            s->g_ott = 0;
        if (s->rv_on) {                  /* two samples in, one step; out between the steps' outputs */
            s->rv_in += xl + xr;
            if (++s->rv_half == 2u) {
                s->rv_pl = s->rv_ol;
                s->rv_pr = s->rv_or;
                rv_step(s, s->rv_in * 0.25f, decay, &s->rv_ol, &s->rv_or);
                s->rv_in = 0;
                s->rv_half = 0;
                xl += s->g_rv * s->rv_ol;
                xr += s->g_rv * s->rv_or;
            } else {
                xl += s->g_rv * 0.5f * (s->rv_pl + s->rv_ol);
                xr += s->g_rv * 0.5f * (s->rv_pr + s->rv_or);
            }
        }
        if (s->g_ott > 0) {              /* OTT: three bands, each up (to +16 dB) or down to -10 dB, stereo-linked */
            float bl[3], br[3], ku = s->g_ott * 0.8f, kd = s->g_ott * 0.5f;
            uint32_t b;
            const float c1 = 0.021f, c2 = 0.30f;   /* the splits, ~150 Hz and ~2.5 kHz at 44.1 kHz */
            s->ott_lp[0][0] += c1 * (xl - s->ott_lp[0][0]);
            s->ott_lp[0][1] += c1 * (xr - s->ott_lp[0][1]);
            bl[0] = s->ott_lp[0][0], br[0] = s->ott_lp[0][1];
            s->ott_lp[1][0] += c2 * ((xl - bl[0]) - s->ott_lp[1][0]);
            s->ott_lp[1][1] += c2 * ((xr - br[0]) - s->ott_lp[1][1]);
            bl[1] = s->ott_lp[1][0], br[1] = s->ott_lp[1][1];
            bl[2] = xl - bl[0] - bl[1], br[2] = xr - br[0] - br[1];   /* (the three add back to the input) */
            xl = xr = 0;
            for (b = 0; b < 3u; b++) {      /* (the gains every 4 samples, from the first; the envelopes every one) */
                float al = bl[b] < 0 ? -bl[b] : bl[b], ar = br[b] < 0 ? -br[b] : br[b], a = al > ar ? al : ar;
                float e = s->ott_env[b], g;
                e += (a > e ? 0.01f : 0.0003f) * (a - e);   /* ~2 ms up, ~75 ms down */
                FLUSH(e);
                s->ott_env[b] = e;
                if (s->ott_n == 0u) {
                    g = e > 0.001f ? (float)R_EXP2((real)((e < 0.3f ? ku : kd) * (float)R_LOG2F((real)(0.3f / e))))
                                   : 1.0f;   /* (quieter than -60 dB: left alone) */
                    s->ott_g[b] = clampf(g, 0.25f, 6.0f);
                }
                g = s->ott_g[b];
                xl += bl[b] * g;
                xr += br[b] * g;
            }
            s->ott_n = (s->ott_n + 1u) & 3u;
            xl *= 1.0f - 0.15f * s->g_ott;
            xr *= 1.0f - 0.15f * s->g_ott;
            FLUSH(s->ott_lp[0][0]);
            FLUSH(s->ott_lp[0][1]);
            FLUSH(s->ott_lp[1][0]);
            FLUSH(s->ott_lp[1][1]);
        }
        l[i] = xl;
        r[i] = xr;
    }
    if (bad(s->rv_t1) || bad(s->rv_t2) || bad(s->rv_ol) || bad(s->rv_or))   /* never non-finite */
        rv_clear(s);
    for (i = 0; i < 3u; i++)
        if (bad(s->ott_env[i]) || bad(s->ott_lp[i % 2u][0]) || bad(s->ott_lp[i % 2u][1])) {
            s->ott_env[0] = s->ott_env[1] = s->ott_env[2] = 0;
            s->ott_g[0] = s->ott_g[1] = s->ott_g[2] = 1;
            s->ott_n = 0;
            s->ott_lp[0][0] = s->ott_lp[0][1] = s->ott_lp[1][0] = s->ott_lp[1][1] = 0;
        }
}

void splfm_fx(splfm_t *s, const float *mono, float *l, float *r, uint32_t n)
{
    uint32_t i;
    float t_drive, t_dry, t_wet, t_fb, t_dt, t_ch, ch_inc;
    int settled, ch_on, side_on = (int)s->side_on;
    const float *side = s->side;
    uint32_t side_n = s->side_pos;
    float cg = (float)(1 - R_EXP((real)(-1.0f / (0.02f * s->sr))));   /* setTargetAtTime: tau 20 ms, 50 ms */
    float ct = (float)(1 - R_EXP((real)(-1.0f / (0.05f * s->sr))));
    fx_targets(s, &t_drive, &t_dry, &t_wet, &t_fb, &t_dt);
    settled = s->g_drive == t_drive && s->g_dry == t_dry && s->g_wet == t_wet && s->g_fb == t_fb && s->d_time == t_dt;
    t_ch = s->p[SPLFM_CHORUS_MIX];
    ch_on = t_ch > 0 || s->g_ch > 0;
    ch_inc = s->p[SPLFM_CHORUS_RATE] / s->sr;
    for (i = 0; i < n; i++) {
        float x, xl, xr, yl, yr, inl, inr, fr;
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
        xl = xr = x;
        if (side_on && i < side_n) {    /* the unison's spread: mid +- side (the side not driven: kept clean) */
            float sd = side[i] * s->g_drive;
            xl = x + sd;
            xr = x - sd;
        }
        /* chorus: two taps 7-13 ms back, a quarter cycle apart (a triangle), on the dry (the delay's send stays x) */
        {
            float cm = 0.5f * (xl + xr);
            s->ch_buf[s->ch_pos] = bad(cm) ? 0.0f : cm;   /* (its line: never non-finite) */
        }
        if (ch_on) {
            float pl, pr, wl = 0, wr = 0, dl0;
            uint32_t j;
            glide(&s->g_ch, t_ch, cg);
            if (t_ch == 0 && s->g_ch < 1e-4f)
                s->g_ch = 0;
            s->ch_ph += ch_inc;
            if (s->ch_ph >= 1.0f)
                s->ch_ph -= 1.0f;
            pl = s->ch_ph < 0.5f ? s->ch_ph * 2.0f : 2.0f - s->ch_ph * 2.0f;
            pr = s->ch_ph + 0.25f;
            pr = pr >= 1.0f ? pr - 1.0f : pr;
            pr = pr < 0.5f ? pr * 2.0f : 2.0f - pr * 2.0f;
            for (j = 0; j < 2u; j++) {
                float dd = (0.007f + 0.006f * (j ? pr : pl)) * s->sr, w;
                uint32_t k = (uint32_t)dd;
                float f = dd - (float)k, a = s->ch_buf[(s->ch_pos - k) & (SPLFM_CHORUS_LEN - 1u)],
                      b = s->ch_buf[(s->ch_pos - k - 1u) & (SPLFM_CHORUS_LEN - 1u)];
                w = a + (b - a) * f;
                if (j)
                    wr = w;
                else
                    wl = w;
            }
            dl0 = 1.0f - 0.35f * s->g_ch;
            xl = xl * dl0 + wl * 0.8f * s->g_ch;
            xr = xr * dl0 + wr * 0.8f * s->g_ch;
        }
        s->ch_pos = (s->ch_pos + 1u) & (SPLFM_CHORUS_LEN - 1u);
        /* the ping-pong: send -> L; L -> fb -> R; R -> fb -> L */
        dl_at(s->dlen, s->dpos, s->d_time, &i0, &i1, &fr);   /* (one position for both channels) */
        yl = dl_read(s->dl, i0, i1, fr);
        yr = dl_read(s->dr, i0, i1, fr);
        inl = x + s->g_fb * yr;
        inr = s->g_fb * yl;
        s->dl[s->dpos] = dl_word(inl);
        s->dr[s->dpos] = dl_word(inr);
        s->dpos = s->dpos + 1u < s->dlen ? s->dpos + 1u : 0u;
        l[i] = (xl * s->g_dry + yl * s->g_wet) * s->out_gain;
        r[i] = (xr * s->g_dry + yr * s->g_wet) * s->out_gain;
    }
    s->side_on = 0;
    s->side_pos = 0;
    fx_more(s, l, r, n);
    for (i = 0; i < 48u; i++)            /* the oversampler's state: never non-finite */
        if ((i < 32u && bad(s->up_z[i])) || bad(s->dn_z[i])) {
            for (i = 0; i < 32u; i++)
                s->up_z[i] = 0.0f;
            for (i = 0; i < 48u; i++)
                s->dn_z[i] = 0.0f;
            break;
        }
}

/* ---- the player: keys, the arp, its clock ---- */
const char *const SPLFM_ARP_MODE_NAMES[4] = {"UP", "DOWN", "UP-DN", "RAND"};
const char *const SPLFM_ARP_RATE_NAMES[6] = {"1/4", "1/8", "1/8T", "1/16", "1/16T", "1/32"};
static const uint8_t ARP_TICKS[6] = {24, 12, 8, 6, 4, 3};
static void list_rm(int32_t *n_, float *v_, uint32_t *cnt, int32_t note)
{
    uint32_t i, j;
    for (i = 0; i < *cnt; i++)
        if (n_[i] == note) {
            for (j = i + 1u; j < *cnt; j++)
                n_[j - 1u] = n_[j], v_[j - 1u] = v_[j];
            (*cnt)--;
            return;
        }
}
static void list_add(int32_t *n_, float *v_, uint32_t *cnt, int32_t note, float vel)
{
    list_rm(n_, v_, cnt, note);
    if (*cnt == SPLFM_MAX_HELD)          /* full: the oldest goes */
        list_rm(n_, v_, cnt, n_[0]);
    n_[*cnt] = note, v_[*cnt] = vel;
    (*cnt)++;
}
static void arp_stop_note(splfm_t *s)
{
    if (s->pl.cur >= 0)
        splfm_note_off(s, s->pl.cur);
    s->pl.cur = -1;
    s->pl.off_in = -1;
}
static void clock_reset(splfm_t *s)      /* from the top: the next tick now */
{
    s->pl.pos = 0;
    s->pl.k = 0;
    s->pl.tick = 0;
    s->pl.count = 0;
    s->pl.nq = 0;                        /* (an outside clock: from its next tick) */
}
void splfm_key(splfm_t *s, int32_t note, float vel, int down)
{
    if (down)
        list_add(s->pl.phys, s->pl.phys_v, &s->pl.nphys, note, vel);
    else
        list_rm(s->pl.phys, s->pl.phys_v, &s->pl.nphys, note);
    if (!s->pl.arp) {
        if (down)
            splfm_note_on(s, note, vel);
        else
            splfm_note_off(s, note);
        return;
    }
    if (down) {
        if (s->pl.arp == 2 && s->pl.nphys == 1u)   /* LATCH: a new chord when every key was up */
            s->pl.nheld = 0;
        if (s->pl.nheld == 0u && !s->sq.on)   /* the first note: the clock from the top, the note now (the */
            clock_reset(s);                   /* sequencer playing: in time with it) */
        list_add(s->pl.held, s->pl.held_v, &s->pl.nheld, note, vel);
    } else if (s->pl.arp == 1) {
        list_rm(s->pl.held, s->pl.held_v, &s->pl.nheld, note);
        if (s->pl.nheld == 0u)
            arp_stop_note(s);
    }
}
void splfm_arp(splfm_t *s, int32_t state)
{
    uint32_t i;
    int32_t was = s->pl.arp;
    state = state < 0 ? 0 : state > 2 ? 2 : state;
    if (state == was)
        return;
    s->pl.arp = state;
    if (was == 0) {                      /* on: the keys held stop sounding, and the arp plays them */
        for (i = 0; i < s->pl.nphys; i++)
            splfm_note_off(s, s->pl.phys[i]);
        s->pl.nheld = 0;
        for (i = 0; i < s->pl.nphys; i++)
            list_add(s->pl.held, s->pl.held_v, &s->pl.nheld, s->pl.phys[i], s->pl.phys_v[i]);
        if (!s->sq.on)
            clock_reset(s);
    } else if (state == 0) {             /* off: the arp's note ends; the keys still down play again */
        arp_stop_note(s);
        s->pl.nheld = 0;
        for (i = 0; i < s->pl.nphys; i++)
            splfm_note_on(s, s->pl.phys[i], s->pl.phys_v[i]);
    } else if (state == 1) {             /* latch off: only the keys still down */
        s->pl.nheld = 0;
        for (i = 0; i < s->pl.nphys; i++)
            list_add(s->pl.held, s->pl.held_v, &s->pl.nheld, s->pl.phys[i], s->pl.phys_v[i]);
        if (!s->pl.nheld)
            arp_stop_note(s);
    }
}
const char *const SPLFM_SCALE_NAMES[6] = {"MIN", "PENT", "MAJ", "DOR", "PHR", "CHROM"};
const char *const SPLFM_NOTE_NAMES[12] = {"C", "C#", "D", "Eb", "E", "F", "F#", "G", "Ab", "A", "Bb", "B"};
static const uint16_t SCALE_PCS[5] = {   /* the pitch classes of each (bit k: k semitones over the root) */
    0x5ADu, 0x4A9u, 0xAB5u, 0x6ADu, 0x5ABu};
int32_t splfm_snap(const splfm_t *s, int32_t note)
{
    int32_t sc = iround(s->p[SPLFM_SCALE]), root = iround(s->p[SPLFM_ROOT]), pc, d;
    if (sc < 0 || sc > 4)
        return note;
    pc = ((note - root) % 12 + 12) % 12;
    for (d = 0; d < 12 && !(SCALE_PCS[sc] >> ((pc - d + 12) % 12) & 1u); d++)
        ;
    return note - d < 0 ? note - d + 12 : note - d;
}
static void seq_stop_note(splfm_t *s)
{
    if (s->sq.cur >= 0)
        splfm_note_off(s, s->sq.cur);
    s->sq.cur = -1;
    s->sq.off_in = -1;
}
void splfm_seq_step(splfm_t *s, uint32_t step, int32_t note, int acc)
{
    if (step >= SPLFM_STEPS)
        return;
    s->sq.note[step] = (int8_t)(note < 0 ? -1 : note > 127 ? 127 : note);
    s->sq.acc = (uint16_t)(acc ? s->sq.acc | 1u << step : s->sq.acc & ~(1u << step));
}
void splfm_seq_len(splfm_t *s, uint32_t len)
{
    s->sq.len = len < 1u ? 1u : len > SPLFM_STEPS ? SPLFM_STEPS : len;
    if (s->sq.step >= (int32_t)s->sq.len)
        s->sq.step = 0;
}
void splfm_seq_run(splfm_t *s, int on)
{
    if (!on == !s->sq.on)
        return;
    if (on) {
        if (!(s->pl.arp && s->pl.nheld))   /* the clock idle: from the top (else in time with the arp) */
            clock_reset(s);
        s->sq.step = 0;
        s->sq.shown = -1;
        s->sq.on = 1;
    } else {
        s->sq.on = 0;
        s->sq.shown = -1;
        seq_stop_note(s);
    }
}
static float tick_len(const splfm_t *s)
{
    return s->pl.ext && s->pl.ext_len > 0 ? s->pl.ext_len : s->sr * 60.0f / (s->p[SPLFM_BPM] * 24.0f);
}
/* tick k of an 8th (0..11): when it falls, in samples from the 8th's start (the Lab's swingOffset: the 8th warped
 * piecewise-linearly so its off-beat 16th lands up to a third of a 16th late; no tick overtakes the next) */
static float tick_at(const splfm_t *s, int32_t k, float dur)
{
    float sw = s->p[SPLFM_SWING], p = (float)k / 12.0f, m = 0.5f + sw / 3.0f;
    float w = p < 0.5f ? p / 0.5f * m : m + (p - 0.5f) / 0.5f * (1.0f - m);
    return w * 12.0f * dur;
}
void splfm_ext(splfm_t *s, int on)
{
    if (!on == !s->pl.ext)
        return;
    if (!on)                             /* the tempo's clock: its next tick now */
        s->pl.pos = tick_at(s, s->pl.k, tick_len(s));
    s->pl.ext = on;
    s->pl.nq = 0;
}
void splfm_ext_tick(splfm_t *s, float at, float len)
{
    uint32_t j;
    if (len > 0)
        s->pl.ext_len = len;
    if (!s->pl.ext || !((s->pl.arp && s->pl.nheld) || s->sq.on) || s->pl.nq >= 8u)
        return;                          /* (nothing on the clock: no tick to keep) */
    j = (s->pl.k + s->pl.nq) % 12u;      /* (its place in its 8th: the swing's delay) */
    len = tick_len(s);
    s->pl.q[s->pl.nq++] = (at < 0 ? 0 : at) + tick_at(s, (int32_t)j, len) - (float)j * len;
}
static void arp_step(splfm_t *s)         /* the arp's next note (the Lab's arpPick, over ARP_OCT octaves) */
{
    int32_t sorted[SPLFM_MAX_HELD];
    float vel[SPLFM_MAX_HELD];
    uint32_t n = s->pl.nheld, i, j, octs = (uint32_t)iround(clampf(s->p[SPLFM_ARP_OCT], 1, 4)), len, c, idx;
    int32_t mode = iround(s->p[SPLFM_ARP_MODE]);
    arp_stop_note(s);
    if (!n)
        return;
    for (i = 0; i < n; i++)              /* by pitch */
        sorted[i] = s->pl.held[i], vel[i] = s->pl.held_v[i];
    for (i = 1; i < n; i++)
        for (j = i; j > 0 && sorted[j - 1u] > sorted[j]; j--) {
            int32_t t = sorted[j];
            float tv = vel[j];
            sorted[j] = sorted[j - 1u], vel[j] = vel[j - 1u];
            sorted[j - 1u] = t, vel[j - 1u] = tv;
        }
    len = n * octs, c = s->pl.count++;
    switch (mode) {
    case 1: idx = len - 1u - c % len; break;
    case 2:
        if (len == 1u) {
            idx = 0;
        } else {
            uint32_t cyc = 2u * len - 2u, q = c % cyc;
            idx = q < len ? q : cyc - q;
        }
        break;
    case 3: {
        uint32_t x = s->pl.rng ? s->pl.rng : 0x9E3779B9u;
        x ^= x << 13, x ^= x >> 17, x ^= x << 5;
        s->pl.rng = x;
        idx = (x >> 8) % len;
        break;
    }
    default: idx = c % len; break;
    }
    {
        int32_t note = sorted[idx % n] + 12 * (int32_t)(idx / n);
        if (note > 127)
            note = 127;
        s->pl.cur = note;
        splfm_note_on(s, note, vel[idx % n]);
        s->pl.off_in = clampf(s->p[SPLFM_ARP_GATE], 0.05f, 1) *
                       (float)ARP_TICKS[iround(clampf(s->p[SPLFM_ARP_RATE], 0, 5))] * tick_len(s);
    }
}
static void seq_tick(splfm_t *s)         /* the sequencer's next step (the Lab's: a 16th, the gate 0.8 of it) */
{
    int32_t i = s->sq.step, note = s->sq.note[i];
    seq_stop_note(s);
    s->sq.shown = i;
    s->sq.step = i + 1 >= (int32_t)s->sq.len ? 0 : i + 1;
    if (note < 0)
        return;
    s->sq.cur = note;
    splfm_note_on(s, note, s->sq.acc >> i & 1u ? 1.0f : 0.72f);
    s->sq.off_in = 0.8f * 6.0f * tick_len(s);
}
/* the clock's next event, in samples from now (a tick or a note ending), or n when none falls in the block */
static uint32_t clock_next(const splfm_t *s, uint32_t n, float dur)
{
    float t = !s->pl.running ? (float)n : !s->pl.ext ? tick_at(s, s->pl.k, dur) - s->pl.pos :
              s->pl.nq ? s->pl.q[0] : (float)n;
    if (s->pl.off_in >= 0 && s->pl.off_in < t)
        t = s->pl.off_in;
    if (s->sq.off_in >= 0 && s->sq.off_in < t)
        t = s->sq.off_in;
    if (t <= 0)
        return 0;
    return t >= (float)n ? n : (uint32_t)t + ((float)(uint32_t)t < t);
}
static void clock_tick(splfm_t *s)       /* a tick: what steps on it */
{
    uint32_t rt = ARP_TICKS[iround(clampf(s->p[SPLFM_ARP_RATE], 0, 5))];
    if (s->pl.arp && s->pl.nheld && s->pl.tick % rt == 0u)
        arp_step(s);
    if (s->sq.on && s->pl.tick % 6u == 0u)
        seq_tick(s);
    s->pl.tick++;
}
static void clock_go(splfm_t *s, uint32_t m, float dur)   /* m samples on; then what falls due */
{
    if (s->pl.off_in >= 0) {
        s->pl.off_in -= (float)m;
        if (s->pl.off_in <= 0)
            arp_stop_note(s);
    }
    if (s->sq.off_in >= 0) {
        s->sq.off_in -= (float)m;
        if (s->sq.off_in <= 0)
            seq_stop_note(s);
    }
    if (!s->pl.running)
        return;
    if (s->pl.ext) {                     /* an outside clock: its ticks as they fall */
        uint32_t i;
        for (i = 0; i < s->pl.nq; i++)
            s->pl.q[i] -= (float)m;
        while (s->pl.nq && s->pl.q[0] <= 0) {
            clock_tick(s);
            for (i = 1; i < s->pl.nq; i++)
                s->pl.q[i - 1u] = s->pl.q[i];
            s->pl.nq--;
            s->pl.k = s->pl.k + 1 == 12 ? 0 : s->pl.k + 1;
        }
        return;
    }
    s->pl.pos += (float)m;
    while (tick_at(s, s->pl.k, dur) <= s->pl.pos) {
        clock_tick(s);
        if (++s->pl.k == 12) {           /* the next 8th: its own count from 0 (the floats stay small) */
            s->pl.k = 0;
            s->pl.pos -= 12.0f * dur;
        }
    }
}
void splfm_play(splfm_t *s, float *mono, uint32_t n)
{
    float dur = tick_len(s);
    uint32_t done = 0, guard = 0;
    splfm_voice_begin(s);
    s->pl.running = (s->pl.arp && s->pl.nheld) || s->sq.on;
    if (!s->pl.running && s->pl.off_in < 0 && s->sq.off_in < 0) {   /* nothing on the clock: one span (the same as splfm_process) */
        splfm_voice_render(s, mono, n);
        return;
    }
    while (done < n && guard++ < 64u) {
        uint32_t m = clock_next(s, n - done, dur);
        if (m)
            splfm_voice_render(s, mono + done, m);
        clock_go(s, m, dur);
        done += m;
        s->pl.running = (s->pl.arp && s->pl.nheld) || s->sq.on;
    }
    if (done < n)                        /* (never, but a block is always whole) */
        splfm_voice_render(s, mono + done, n - done);
}

void splfm_process(splfm_t *s, float *l, float *r, uint32_t n)
{
    float mono[SPLFM_BLOCK];
    while (n) {
        uint32_t m = n < SPLFM_BLOCK ? n : SPLFM_BLOCK;
        splfm_play(s, mono, m);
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
