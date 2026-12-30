/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 SPLNTR (splntrAVdesigns) */
/* splfm-core's unit tests, on the device build (512-sample int16 tables, float, fastmath): the tables, the
 * parameters, the fx (the drive's bounds and the ping-pong delay's echoes, timed and weighed), the limiter, and a
 * fuzz that throws everything at it, non-finite values included, and checks nothing non-finite comes out.
 * The voice itself is checked against the JS one by golden.mjs. */
#include <stdio.h>
#include <string.h>
#include <math.h>
#include "splfm_core.h"
#include "fastmath.h"
#include "fx_exact.h"

#define SR 44100.0f
static splfm_wt_t wt[SPLFM_WT_LEN];
static union { float scratch[SPLFM_TABLES_SCRATCH]; int16_t d[2][SPLFM_DELAY_LEN(44100)]; } pool;
static splfm_t s;
static int fails, checks;

#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static int is_finite(float x) { union { float f; uint32_t u; } b; b.f = x; return (b.u & 0x7F800000u) != 0x7F800000u; }
static uint32_t lcg = 12345u;
static float frand(void) { lcg = lcg * 1664525u + 1013904223u; return (float)(lcg >> 8) / 16777216.0f; }
static float nan_f(void) { union { float f; uint32_t u; } b; b.u = 0x7FC00000u; return b.f; }
static float inf_f(void) { union { float f; uint32_t u; } b; b.u = 0x7F800000u; return b.f; }

static int16_t rvb[SPLFM_REVERB_LEN(48000)];
static void fresh(void)
{
    splfm_init(&s, SR, wt, pool.d[0], pool.d[1]);
    splfm_reverb_mem(&s, rvb, SPLFM_REVERB_LEN(48000));
}

static void test_tables(void)
{
    uint32_t f, i, m;
    for (m = 0; m < SPLFM_WT_MIPS; m++)
        for (f = 0; f < SPLFM_WT_FRAMES; f++) {
            const splfm_wt_t *t = wt + (m * SPLFM_WT_FRAMES + f) * (SPLFM_WT_SIZE + 1u);
            int32_t pk = 0;
            for (i = 0; i < SPLFM_WT_SIZE; i++)
                pk = t[i] > pk ? t[i] : -t[i] > pk ? -t[i] : pk;
            CHECK(pk >= 32766, "table %u/%u not peak-normalised (%d)", m, f, pk);
            CHECK(t[SPLFM_WT_SIZE] == t[0], "table %u/%u guard sample", m, f);
        }
    /* frame 0 is a sine: a quarter cycle in, its peak */
    CHECK(wt[SPLFM_WT_SIZE / 4u] >= 32766, "frame 0 is not a sine");
}

static void test_params(void)
{
    uint32_t i;
    fresh();
    for (i = 0; i < SPLFM_NPARAM; i++)
        CHECK(SPLFM_PRESETS[0].v[i] == SPLFM_PARAMS[i].def, "preset Init's %s is not the default", SPLFM_PARAMS[i].id);
    CHECK(!strcmp(SPLFM_PRESETS[SPLFM_NPRESETS - 1u].name, "Shimmer"), "the presets' order");
    splfm_set(&s, SPLFM_CUTOFF, 99999.0f);
    CHECK(s.p[SPLFM_CUTOFF] == 18000.0f, "cutoff not clamped to 18000 (%g)", s.p[SPLFM_CUTOFF]);
    splfm_set(&s, SPLFM_ATTACK, -1.0f);
    CHECK(s.p[SPLFM_ATTACK] == 0.001f, "attack not clamped up to 1 ms");
    splfm_set(&s, SPLFM_RES, nan_f());
    CHECK(s.p[SPLFM_RES] == 0.2f, "a NaN changed a parameter");
    splfm_set(&s, SPLFM_LEVEL, inf_f());
    CHECK(s.p[SPLFM_LEVEL] == 0.8f, "an infinity changed a parameter");
    splfm_set(&s, 999u, 1.0f);           /* (no such id: nothing happens) */
}

/* the ping-pong delay's echoes: an impulse small enough that the drive is near-linear (tanh(x)/tanh(1)) */
static void test_delay(void)
{
    static float mono[44100 * 2], l[44100 * 2], r[44100 * 2];
    const uint32_t n = 44100u * 2u, t0 = 4410u, D = 11025u;   /* 1/8: 0.25 s */
    const float a = 0.05f, lin = a / 0.76159416f;              /* tanh(1) */
    uint32_t i;
    float pk[4] = {0};
    uint32_t at[4] = {0};
    fresh();
    splfm_set(&s, SPLFM_DRIVE, 0.0f);
    splfm_set(&s, SPLFM_MIX, 1.0f);
    splfm_set(&s, SPLFM_DELAY_TIME, 1.0f);
    splfm_set(&s, SPLFM_FEEDBACK, 0.0f);                       /* 20 % */
    for (i = 0; i < 44100u; i++) {                             /* a second for the gains and the time to settle */
        float z = 0.0f, zl, zr;
        splfm_fx(&s, &z, &zl, &zr, 1);
    }
    memset(mono, 0, sizeof mono);
    mono[t0] = a;
    splfm_fx(&s, mono, l, r, n);
    for (i = 0; i < n; i++) {                                  /* the peaks: dry, L at D, R at 2D, L at 3D */
        float al = fm_fabsf(l[i]), ar = fm_fabsf(r[i]);
        int w = i < t0 + D / 2u ? 0 : i < t0 + 3u * D / 2u ? 1 : i < t0 + 5u * D / 2u ? 2 : 3;
        float v = w == 2 ? ar : al;
        if (v > pk[w]) {
            pk[w] = v;
            at[w] = i;
        }
    }
    CHECK(at[0] - t0 < 16u, "dry impulse late by %u", at[0] - t0);   /* (the oversampler's latency) */
    CHECK(at[1] - at[0] == D, "L echo at %u, not %u", at[1] - at[0], D);
    CHECK(at[2] - at[0] == 2u * D, "R echo at %u, not %u", at[2] - at[0], 2u * D);
    CHECK(at[3] - at[0] == 3u * D, "L second echo at %u, not %u", at[3] - at[0], 3u * D);
    /* weights: dry 0.65 x 0.9, wet 0.9 x 0.9, and 20 % each way round */
    CHECK(fm_fabsf(pk[1] / pk[0] - 0.9f / 0.65f) < 0.03f, "wet/dry %g, not %g", pk[1] / pk[0], 0.9f / 0.65f);
    CHECK(fm_fabsf(pk[2] / pk[1] - 0.2f) < 0.01f, "R/L %g, not 0.2", pk[2] / pk[1]);
    CHECK(fm_fabsf(pk[3] / pk[2] - 0.2f) < 0.01f, "L/R %g, not 0.2", pk[3] / pk[2]);
    CHECK(pk[1] > lin * 0.81f * 0.6f, "the echo's level");      /* (spread by the oversampler: peak, not sum) */
    CHECK(fm_fabsf(r[at[1]]) < 1e-3f, "the first echo leaked into R");
}

/* the drive: bounded by its make-up gain at any input (WaveShaper clamps its input to the curve) */
static void test_drive(void)
{
    static float mono[4096], l[4096], r[4096];
    float d;
    for (d = 0.0f; d <= 1.0f; d += 0.25f) {
        uint32_t i;
        float pk = 0.0f;
        fresh();
        splfm_set(&s, SPLFM_DRIVE, d);
        splfm_set(&s, SPLFM_MIX, 0.0f);
        for (i = 0; i < 4096u; i++)
            mono[i] = 0.0f;
        for (i = 0; i < 12u; i++)        /* the gains glide (20 ms): settled first */
            splfm_fx(&s, mono, l, r, 4096);
        for (i = 0; i < 4096u; i++)
            mono[i] = 4.0f * fm_sinf(6.2831853f * 220.0f * (float)i / SR);
        splfm_fx(&s, mono, l, r, 4096);
        for (i = 0; i < 4096u; i++)
            pk = fm_maxf(pk, fm_fabsf(l[i]));
        /* (the bound plus the oversampler's ringing on a clipped edge: a half-band's Gibbs, under 10 %, as the browser's) */
        CHECK(pk <= 0.9f / (1.0f + 0.9f * d) * 1.10f, "drive %g: peak %g over its bound", d, pk);
        CHECK(pk > 0.9f / (1.0f + 0.9f * d) * 0.85f, "drive %g: peak %g, too quiet", d, pk);
    }
}

static void test_limit(void)
{
    float l[1024], r[1024];
    uint32_t i;
    int ok = 1;
    fresh();
    for (i = 0; i < 1024u; i++) {
        l[i] = 3.0f * fm_sinf((float)i * 0.05f);
        r[i] = -l[i];
    }
    splfm_limit(&s, l, r, 1024, 0.98f);
    for (i = 0; i < 1024u; i++)
        ok &= fm_fabsf(l[i]) <= 0.98f && fm_fabsf(r[i]) <= 0.98f;
    CHECK(ok, "the limiter let a sample over its ceiling");
    for (i = 0; i < 1024u; i++)
        l[i] = r[i] = 0.1f;
    for (i = 0; i < 40u; i++)                                  /* 1 s: back to unity */
        splfm_limit(&s, l, r, 1024, 0.98f), l[0] = r[0] = 0.1f;
    CHECK(fm_fabsf(s.lim_g - 1.0f) < 1e-3f, "the limiter did not release (%g)", s.lim_g);
}

static void test_fuzz(void)
{
    static float l[SPLFM_BLOCK * 8], r[SPLFM_BLOCK * 8];
    uint32_t step, i, bad = 0;
    float pk = 0.0f;
    fresh();
    for (step = 0; step < 20000u; step++) {
        float x = frand();
        if (x < 0.10f)
            splfm_patch(&s, SPLFM_PRESETS[(uint32_t)(frand() * SPLFM_NPRESETS) % SPLFM_NPRESETS].v);
        else if (x < 0.25f) {                                   /* any parameter, anywhere: in range, out, non-finite */
            uint32_t id = (uint32_t)(frand() * SPLFM_NPARAM) % SPLFM_NPARAM;
            float y = frand(), v = y < 0.05f ? nan_f() : y < 0.1f ? -inf_f() : (frand() * 2.4f - 0.2f) * SPLFM_PARAMS[id].max;
            splfm_set(&s, id, v);
        } else if (x < 0.6f)
            splfm_note_on(&s, (int32_t)(frand() * 128.0f), frand() < 0.05f ? nan_f() : frand());
        else if (x < 0.8f)
            splfm_note_off(&s, (int32_t)(frand() * 128.0f));
        else if (x < 0.9f)
            splfm_all_off(&s);
        else
            splfm_bend(&s, frand() < 0.1f ? inf_f() : frand() * 48.0f - 24.0f);
        splfm_process(&s, l, r, SPLFM_BLOCK * (1u + (uint32_t)(frand() * 7.0f)));
        for (i = 0; i < SPLFM_BLOCK; i++) {
            if (!is_finite(l[i]) || !is_finite(r[i]))
                bad++;
            else
                pk = fm_maxf(pk, fm_maxf(fm_fabsf(l[i]), fm_fabsf(r[i])));
        }
    }
    CHECK(bad == 0, "fuzz: %u non-finite samples", bad);
    CHECK(pk < 4.0f, "fuzz: a sample at %g", pk);
}

static void test_determinism(void)
{
    static float a[2][44100], b[2][44100];
    int t;
    for (t = 0; t < 2; t++) {
        float (*o)[44100] = t ? b : a;
        fresh();
        splfm_patch(&s, SPLFM_PRESETS[9].v);                    /* Shimmer: the S&H LFO */
        splfm_note_on(&s, 60, 1.0f);
        splfm_process(&s, o[0], o[1], 44032u);
    }
    CHECK(!memcmp(a, b, sizeof a), "two renders differ");
}

/* a long tail never leaves a denormal in the state (they cost ~100x on x86 and in WebAssembly) */
static int normal_or_zero(float x)
{
    union { float f; uint32_t u; } b;
    b.f = x;
    return (b.u & 0x7F800000u) != 0u || (b.u & 0x7FFFFFu) == 0u;
}
static void test_denormals(void)
{
    static float l[SPLFM_BLOCK], r[SPLFM_BLOCK];
    uint32_t p, i, k, bad = 0;
    for (p = 0; p < SPLFM_NPRESETS; p++) {
        fresh();
        splfm_patch(&s, SPLFM_PRESETS[p].v);
        splfm_note_on(&s, 60, 1.0f);
        for (i = 0; i < 44100u * 20u / SPLFM_BLOCK; i++) {   /* 20 s held: a sustain of 0 decays all the way */
            if (i == 44100u * 10u / SPLFM_BLOCK)
                splfm_note_off(&s, 60);
            splfm_process(&s, l, r, SPLFM_BLOCK);
            for (k = 0; k < SPLFM_BLOCK; k++)
                bad += !normal_or_zero(l[k]) || !normal_or_zero(r[k]);
            bad += !normal_or_zero(s.v[0].env) + !normal_or_zero(s.v[0].mod_env) + !normal_or_zero(s.v[0].f[0]) + !normal_or_zero(s.v[0].f[1]);
            for (k = 0; k < 32u; k++)
                bad += !normal_or_zero(s.up_z[k]);
            for (k = 0; k < 48u; k++)
                bad += !normal_or_zero(s.dn_z[k]);
        }
        CHECK(bad == 0, "preset %s: %u denormals in its tail", SPLFM_PRESETS[p].name, bad);
    }
}

/* the fx against the F2a reference model (fx_exact.c): every preset's voice through both, a phrase with a release
 * tail, the core's faster fx held to 60 dB SNR of the exact ones (both channels) */
static void test_fx_exact(void)
{
    static fxe_t ref;
    static float mono[SPLFM_BLOCK], l[SPLFM_BLOCK], r[SPLFM_BLOCK], el[SPLFM_BLOCK], er[SPLFM_BLOCK];
    uint32_t p, b, i;
    for (p = 0; p < SPLFM_NPRESETS; p++) {
        const float *v = SPLFM_PRESETS[p].v;
        double sig = 0, err = 0, db;
        fresh();
        fxe_init(&ref, SR, SPLFM_PARAMS[SPLFM_DRIVE].def, SPLFM_PARAMS[SPLFM_MIX].def, SPLFM_PARAMS[SPLFM_DELAY_TIME].def,
                 SPLFM_PARAMS[SPLFM_FEEDBACK].def);
        splfm_patch(&s, v);
        fxe_params(&ref, v[SPLFM_DRIVE], v[SPLFM_MIX], v[SPLFM_DELAY_TIME], v[SPLFM_FEEDBACK]);
        for (b = 0; b < 44100u * 8u / SPLFM_BLOCK; b++) {
            if (b == 10u || b == 900u)
                splfm_note_on(&s, b == 10u ? 48 : 67, 1.0f);
            if (b == 1500u)
                splfm_all_off(&s);
            splfm_voice_begin(&s);
            splfm_voice_render(&s, mono, SPLFM_BLOCK);
            splfm_fx(&s, mono, l, r, SPLFM_BLOCK);
            fxe_process(&ref, mono, el, er, SPLFM_BLOCK);
            for (i = 0; i < SPLFM_BLOCK; i++) {
                sig += (double)el[i] * el[i] + (double)er[i] * er[i];
                err += ((double)l[i] - el[i]) * ((double)l[i] - el[i]) + ((double)r[i] - er[i]) * ((double)r[i] - er[i]);
            }
        }
        db = err == 0 ? 999.0 : 10.0 * log10(sig / err);
        CHECK(db >= 60.0, "preset %s: fx %.1f dB from the exact fx", SPLFM_PRESETS[p].name, db);
        if (db >= 999.0)
            printf("  fx vs exact: %-12s identical\n", SPLFM_PRESETS[p].name);
        else
            printf("  fx vs exact: %-12s %.1f dB\n", SPLFM_PRESETS[p].name, db);
    }
}

/* Phase F2b: POLY / ECO voices and unison */
static float render_peak(uint32_t blocks, float *dlr)   /* the peak, and the largest left-right difference */
{
    static float l[SPLFM_BLOCK], r[SPLFM_BLOCK];
    uint32_t b, i;
    float pk = 0.0f, d = 0.0f;
    for (b = 0; b < blocks; b++) {
        splfm_process(&s, l, r, SPLFM_BLOCK);
        for (i = 0; i < SPLFM_BLOCK; i++) {
            float a = fabsf(l[i]) > fabsf(r[i]) ? fabsf(l[i]) : fabsf(r[i]);
            pk = a > pk ? a : pk;
            d = fabsf(l[i] - r[i]) > d ? fabsf(l[i] - r[i]) : d;
            CHECK(is_finite(l[i]) && is_finite(r[i]), "a non-finite sample");
            if (!is_finite(l[i]))
                return 0.0f;
        }
    }
    if (dlr)
        *dlr = d;
    return pk;
}

static void test_poly(void)
{
    float dlr, pk;
    uint32_t i;
    fresh();                             /* MONO (the default): a chord is one voice, the last note */
    splfm_note_on(&s, 60, 1.0f);
    splfm_note_on(&s, 64, 1.0f);
    splfm_note_on(&s, 67, 1.0f);
    render_peak(8, 0);
    CHECK(splfm_active(&s) == 1u, "MONO sounds %u voices", splfm_active(&s));
    CHECK(s.note == 67, "MONO: not the last note");

    fresh();
    splfm_set(&s, SPLFM_VOICES, 1.0f);   /* POLY: a voice a note, 4 at most, the oldest stolen */
    splfm_note_on(&s, 60, 1.0f);
    splfm_note_on(&s, 64, 1.0f);
    splfm_note_on(&s, 67, 1.0f);
    pk = render_peak(40, 0);
    CHECK(splfm_active(&s) == 3u, "POLY: %u voices for 3 notes", splfm_active(&s));
    CHECK(pk > 0.05f && pk <= 1.5f, "POLY chord level %g", pk);
    splfm_note_on(&s, 71, 1.0f);
    splfm_note_on(&s, 74, 1.0f);
    render_peak(4, 0);
    CHECK(splfm_active(&s) == 4u, "POLY: %u voices for 5 notes", splfm_active(&s));
    for (i = 0; i < 4u; i++)
        CHECK(s.v[i].note != 60, "POLY: the oldest note (60) was not the one stolen");
    splfm_note_on(&s, 64, 0.5f);         /* a note again: its own voice, not a new one */
    render_peak(2, 0);
    CHECK(splfm_active(&s) == 4u, "POLY: a repeated note took another voice");
    splfm_note_off(&s, 64);
    splfm_note_off(&s, 67);
    splfm_note_off(&s, 71);
    splfm_note_off(&s, 74);
    render_peak(400, 0);                 /* 1.2 s: the releases (0.22 s) are over */
    CHECK(splfm_active(&s) == 0u, "POLY: %u voices still sound after note-off", splfm_active(&s));

    fresh();
    splfm_set(&s, SPLFM_VOICES, 2.0f);   /* ECO: 8 */
    for (i = 0; i < 10u; i++)
        splfm_note_on(&s, 48 + (int32_t)i * 2, 1.0f);
    render_peak(8, 0);
    CHECK(splfm_active(&s) == 8u, "ECO: %u voices for 10 notes", splfm_active(&s));
    splfm_set(&s, SPLFM_VOICES, 0.0f);   /* a mode change lets go of them all */
    render_peak(400, 0);
    CHECK(splfm_active(&s) == 0u, "a voice mode change left %u voices sounding", splfm_active(&s));

    /* unison: no spread, mono out (left = right exactly); spread, stereo; 7 copies in POLY are capped at 4 */
    fresh();
    splfm_set(&s, SPLFM_UNISON, 5.0f);
    splfm_set(&s, SPLFM_SPREAD, 0.0f);
    splfm_note_on(&s, 57, 1.0f);
    pk = render_peak(40, &dlr);
    CHECK(pk > 0.05f && dlr == 0.0f, "unison without spread: peak %g, left-right %g", pk, dlr);
    splfm_set(&s, SPLFM_SPREAD, 1.0f);
    pk = render_peak(40, &dlr);
    CHECK(dlr > 0.01f, "unison with spread is not stereo (%g)", dlr);
    CHECK(pk < 1.5f, "unison level %g", pk);
    splfm_all_off(&s);
    render_peak(600, &dlr);              /* the side rings out to nothing, then fx sees none */
    for (i = 0; i < SPLFM_MAX_VOICES; i++)
        CHECK(s.v[i].fs[0] == 0 && s.v[i].fs[1] == 0, "voice %u: the side filter did not settle", i);

    fresh();
    splfm_set(&s, SPLFM_VOICES, 1.0f);
    splfm_set(&s, SPLFM_UNISON, 7.0f);
    splfm_set(&s, SPLFM_DETUNE, 1.0f);
    {
        uint32_t ph3[4], ph4[4];
        for (i = 0; i < 4u; i++)
            splfm_note_on(&s, 60 + (int32_t)i * 3, 1.0f);
        for (i = 0; i < 4u; i++)
            ph3[i] = s.v[i].phase[3], ph4[i] = s.v[i].phase[4];
        pk = render_peak(80, &dlr);
        CHECK(pk > 0.05f && pk < 1.6f, "POLY 4 x unison: level %g", pk);
        for (i = 0; i < 4u; i++)         /* the 4th copy runs, the 5th (past the cap) does not */
            CHECK(s.v[i].phase[3] != ph3[i] && s.v[i].phase[4] == ph4[i] && s.v[i].stage != 0,
                  "POLY 4 x unison 7: voice %u not capped at 4 copies", i);
    }
}

/* the sub (an octave or two under, sine or square) and the noise: there when turned up, nothing when off */
static double band(const float *x, uint32_t n, double hz)   /* the level at one frequency (a single DFT bin) */
{
    double re = 0, im = 0;
    uint32_t i;
    for (i = 0; i < n; i++) {
        re += x[i] * cos(2 * 3.14159265358979 * hz * i / SR);
        im += x[i] * sin(2 * 3.14159265358979 * hz * i / SR);
    }
    return sqrt(re * re + im * im) / n;
}
static void render_mono(float *out, uint32_t n)        /* the voice mix (before the fx) */
{
    uint32_t k;
    for (k = 0; k < n; k += SPLFM_BLOCK) {
        splfm_voice_begin(&s);
        splfm_voice_render(&s, out + k, SPLFM_BLOCK);
        s.side_pos = 0, s.side_on = 0;
    }
}

static void test_sub_noise(void)
{
    static float x[8192], y[8192];
    const double f0 = 440.0 * pow(2.0, (57 - 69 - 12) / 12.0);   /* A3 at the Init's octave -1: 110 Hz */
    double off, on, off2, on2;
    uint32_t i;
    float pk = 0;
    fresh();
    splfm_set(&s, SPLFM_WT_POS, 0.0f);   /* a sine carrier: nothing of its own an octave down */
    splfm_set(&s, SPLFM_FM_AMOUNT, 0.0f);
    splfm_set(&s, SPLFM_SUSTAIN, 1.0f);
    splfm_set(&s, SPLFM_CUTOFF, 18000.0f);
    splfm_note_on(&s, 57, 1.0f);
    render_mono(x, 4096);
    render_mono(x, 8192);
    off = band(x, 8192, f0 / 2);
    splfm_set(&s, SPLFM_SUB_LEVEL, 1.0f);
    render_mono(x, 4096);
    render_mono(x, 8192);
    on = band(x, 8192, f0 / 2);
    CHECK(on > 20 * off && on > 0.02, "sub -1 oct: %g at %g Hz (off %g)", on, f0 / 2, off);
    splfm_set(&s, SPLFM_SUB_OCT, -2.0f);
    render_mono(x, 4096);
    render_mono(x, 8192);
    CHECK(band(x, 8192, f0 / 4) > 0.02 && band(x, 8192, f0 / 2) < 0.2 * band(x, 8192, f0 / 4), "sub -2 oct");
    splfm_set(&s, SPLFM_SUB_SHAPE, 1.0f);   /* square: odd harmonics (3rd at 1/3) */
    render_mono(x, 4096);
    render_mono(x, 8192);
    on2 = band(x, 8192, f0 / 4 * 3) / band(x, 8192, f0 / 4);
    CHECK(on2 > 0.25 && on2 < 0.4, "sub square: its 3rd harmonic at %.2f of the first", on2);
    for (i = 0; i < 8192u; i++)
        pk = fabsf(x[i]) > pk ? fabsf(x[i]) : pk;
    CHECK(pk < 1.0f, "sub square peak %g", pk);

    /* noise: broadband when white, the highs gone when dark */
    fresh();
    splfm_set(&s, SPLFM_LEVEL, 0.0f);    /* the carrier silent: the noise alone */
    splfm_set(&s, SPLFM_SUSTAIN, 1.0f);
    splfm_set(&s, SPLFM_CUTOFF, 18000.0f);
    splfm_set(&s, SPLFM_NOISE_LEVEL, 1.0f);
    splfm_set(&s, SPLFM_NOISE_COLOR, 0.0f);
    splfm_note_on(&s, 57, 1.0f);
    render_mono(y, 8192);
    render_mono(y, 8192);
    off2 = 0, on2 = 0;
    for (i = 0; i < 16u; i++) {
        on2 += band(y, 8192, 8000.0 + i * 37.0);   /* the highs */
        off2 += band(y, 8192, 300.0 + i * 37.0);   /* the lows */
    }
    CHECK(on2 > 0.4 * off2, "white noise: highs %g, lows %g", on2, off2);
    splfm_set(&s, SPLFM_NOISE_COLOR, 1.0f);
    render_mono(y, 8192);
    render_mono(y, 8192);
    on = 0, off = 0;
    for (i = 0; i < 16u; i++) {
        on += band(y, 8192, 8000.0 + i * 37.0);
        off += band(y, 8192, 150.0 + i * 3.0);
    }
    CHECK(on < 0.1 * off, "dark noise: highs %g, lows %g", on, off);
    for (i = 0; i < 8192u; i++)
        CHECK(is_finite(y[i]) && fabsf(y[i]) < 1.5f, "noise sample %u: %g", i, y[i]);
    splfm_note_off(&s, 57);
    for (i = 0; i < 4u; i++)             /* 0.74 s: the release (0.22 s) down to its end, 1e-5 */
        render_mono(y, 8192);
    render_mono(y, 8192);
    pk = 0;
    for (i = 4096; i < 8192u; i++)
        pk = fabsf(y[i]) > pk ? fabsf(y[i]) : pk;
    CHECK(pk == 0.0f, "the noise outlasts its note's release (%g)", pk);
}

/* the wavetable bank: every table builds, peak-normalised and finite, each its own sound; a table change fades the
 * voices out, waits for the build and fades them in; warp moves the sound, stays finite */
static splfm_wt_t wt2[SPLFM_WT_LEN];
static void test_bank(void)
{
    uint32_t id, m, f, i;
    static float x[4096];
    double prev = 0;
    for (id = 0; id < SPLFM_NTABLES; id++) {
        int32_t pk_all = 0;
        double sig = 0;
        splfm_table_build(wt2, pool.scratch, id);
        for (m = 0; m < SPLFM_WT_MIPS; m++)
            for (f = 0; f < SPLFM_WT_FRAMES; f++) {
                const splfm_wt_t *t = wt2 + (m * SPLFM_WT_FRAMES + f) * (SPLFM_WT_SIZE + 1u);
                int32_t pk = 0;
                for (i = 0; i < SPLFM_WT_SIZE; i++)
                    pk = t[i] > pk ? t[i] : -t[i] > pk ? -t[i] : pk;
                CHECK(pk >= 32700, "table %s mip %u frame %u: peak %d", SPLFM_TABLE_NAMES[id], m, f, pk);
                CHECK(t[SPLFM_WT_SIZE] == t[0], "table %s: guard sample", SPLFM_TABLE_NAMES[id]);
                pk_all = pk > pk_all ? pk : pk_all;
            }
        for (i = 0; i < SPLFM_WT_SIZE; i++)   /* a fingerprint of frame 16 of the fullest level */
            sig += (double)wt2[16u * (SPLFM_WT_SIZE + 1u) + i] * (double)(i % 7u + 1u);
        CHECK(id == 0 || sig != prev, "table %s is the same as the one before", SPLFM_TABLE_NAMES[id]);
        prev = sig;
    }
    splfm_table_build(wt2, pool.scratch, 0);
    for (i = 0; i < SPLFM_WT_LEN; i++)
        if (wt2[i] != wt[i])
            break;
    CHECK(i == SPLFM_WT_LEN, "table 0 from the bank is not the website's table");

    /* a change: out in 5 ms, then the host's build, then in */
    splfm_table_build(wt2, pool.scratch, 0);
    splfm_init(&s, SR, wt2, pool.d[0], pool.d[1]);
    splfm_set(&s, SPLFM_SUSTAIN, 1.0f);
    splfm_note_on(&s, 57, 1.0f);
    render_mono(x, 1024);
    CHECK(splfm_table_wanted(&s) < 0, "a table wanted with none asked for");
    splfm_set(&s, SPLFM_TABLE, 8.0f);
    render_mono(x, 512);                 /* 11.6 ms: down by now */
    CHECK(splfm_table_wanted(&s) == 8, "table 8 not wanted (%d)", splfm_table_wanted(&s));
    for (i = 256; i < 512u; i++)
        CHECK(fabsf(x[i]) < 1e-6f, "not silent while the table is built (%g at %u)", x[i], i);   /* (the filter's tail) */
    splfm_table_build(wt2, pool.scratch, 8);
    splfm_table_done(&s, 8);
    render_mono(x, 2048);
    CHECK(s.tfade == 1.0f && fabsf(x[2000]) + fabsf(x[1990]) + fabsf(x[1980]) > 0.0f, "not back after the build");
    {                                    /* warp: each mode changes the sound and stays finite */
        static float y[2048];
        uint32_t w;
        for (w = 1; w <= 3u; w++) {
            double d = 0;
            splfm_set(&s, SPLFM_WARP, 0.0f);
            splfm_set(&s, SPLFM_WARP_AMT, 0.8f);
            render_mono(x, 2048);
            splfm_set(&s, SPLFM_WARP, (float)w);
            render_mono(y, 2048);
            for (i = 0; i < 2048u; i++) {
                CHECK(is_finite(y[i]) && fabsf(y[i]) < 1.5f, "warp %u sample %u: %g", w, i, y[i]);
                d += fabs((double)y[i]) - fabs((double)x[i]);
            }
            CHECK(fabs(d) > 0.0, "warp %u changes nothing", w);
        }
    }
    splfm_table_build(wt, pool.scratch, 0);   /* (the others' tables back) */
}

/* the multimode filter, on white noise (the carrier silent): each type's response by its bands; LP24 steeper than
 * LP12; drive bounded; key tracking keeps a saw's brightness from note to note */
static double band_sum(const float *x, uint32_t n, double f0, double f1)
{
    double e = 0, f;
    for (f = f0; f <= f1; f += (f1 - f0) / 15.0)
        e += band(x, n, f);
    return e / 16.0;
}
static void filter_noise(uint32_t type, float *x)
{
    fresh();
    splfm_set(&s, SPLFM_LEVEL, 0.0f);
    splfm_set(&s, SPLFM_SUSTAIN, 1.0f);
    splfm_set(&s, SPLFM_NOISE_LEVEL, 1.0f);
    splfm_set(&s, SPLFM_NOISE_COLOR, 0.0f);
    splfm_set(&s, SPLFM_CUTOFF, 1000.0f);
    splfm_set(&s, SPLFM_RES, 0.3f);
    splfm_set(&s, SPLFM_FILTER_TYPE, (float)type);
    splfm_note_on(&s, 60, 1.0f);
    render_mono(x, 8192);
    render_mono(x, 8192);
}
static void test_filter(void)
{
    static float x[8192];
    double lo, mi, hi, hi12, hi24;
    uint32_t t, i;
    for (t = 0; t <= 4u; t++) {
        filter_noise(t, x);
        lo = band_sum(x, 8192, 150, 300);
        mi = band_sum(x, 8192, 900, 1100);
        hi = band_sum(x, 8192, 6000, 9000);
        for (i = 0; i < 8192u; i++)
            CHECK(is_finite(x[i]) && fabsf(x[i]) < 2.0f, "filter %u: sample %u is %g", t, i, x[i]);
        switch (t) {
        case 0: case 1:
            CHECK(lo > 8 * hi, "LP%s: lows %g, highs %g", t ? "24" : "12", lo, hi);
            if (t == 0) hi12 = hi / lo; else hi24 = hi / lo;
            break;
        case 2: CHECK(mi > 2 * lo && mi > 2 * hi, "BP: lows %g, middle %g, highs %g", lo, mi, hi); break;
        case 3: CHECK(hi > 8 * lo, "HP: lows %g, highs %g", lo, hi); break;
        case 4: CHECK(mi < 0.5 * lo && mi < 0.5 * hi, "NOTCH: lows %g, middle %g, highs %g", lo, mi, hi); break;
        }
    }
    CHECK(hi24 < 0.5 * hi12, "LP24 is not steeper than LP12 (%g vs %g)", hi24, hi12);

    /* drive: bounded, and it changes the sound */
    {
        double d = 0;
        static float y[8192];
        filter_noise(0, x);
        splfm_set(&s, SPLFM_FILTER_DRIVE, 1.0f);
        render_mono(y, 8192);
        for (i = 0; i < 8192u; i++) {
            CHECK(is_finite(y[i]) && fabsf(y[i]) < 2.0f, "drive: sample %u is %g", i, y[i]);
            d += fabs((double)y[i] - (double)x[i]);
        }
        CHECK(d > 1.0, "drive changes nothing");
    }

    /* key tracking: a saw's 6th harmonic against its fundamental, C3 and C5, cutoff 1 kHz */
    {
        double r[2][2];
        uint32_t trk, nn;
        for (trk = 0; trk < 2u; trk++)
            for (nn = 0; nn < 2u; nn++) {
                double f0 = 440.0 * pow(2.0, ((nn ? 72 : 48) - 69 - 12) / 12.0);   /* (Init's octave -1) */
                fresh();
                splfm_set(&s, SPLFM_WT_POS, 1.0f);
                splfm_set(&s, SPLFM_FM_AMOUNT, 0.0f);
                splfm_set(&s, SPLFM_SUSTAIN, 1.0f);
                splfm_set(&s, SPLFM_CUTOFF, 1000.0f);
                splfm_set(&s, SPLFM_RES, 0.0f);
                splfm_set(&s, SPLFM_KEY_TRACK, trk ? 1.0f : 0.0f);
                splfm_note_on(&s, nn ? 72 : 48, 1.0f);
                render_mono(x, 8192);
                render_mono(x, 8192);
                r[trk][nn] = band(x, 8192, f0 * 6) / band(x, 8192, f0);
            }
        CHECK(r[0][1] < 0.5 * r[0][0], "no tracking: the high note is not darker (%g vs %g)", r[0][1], r[0][0]);
        CHECK(r[1][1] > 0.5 * r[1][0] && r[1][1] < 2 * r[1][0], "tracking: brightness %g vs %g", r[1][1], r[1][0]);
    }
}

/* the MOD ENV and the mod matrix */
static double hi_lo(const float *x)       /* a 2048-sample window's brightness: highs over lows (Hann: no leakage) */
{
    static float w[2048];
    uint32_t i;
    for (i = 0; i < 2048u; i++)
        w[i] = x[i] * (float)(0.5 - 0.5 * cos(2 * 3.14159265358979 * i / 2048));
    return band_sum(w, 2048, 1500, 4000) / (band_sum(w, 2048, 100, 250) + 1e-12);
}
static uint32_t crossings(const float *x, uint32_t n)
{
    uint32_t i, c = 0;
    for (i = 1; i < n; i++)
        c += (x[i - 1] < 0) != (x[i] < 0);
    return c;
}
static void saw_patch(float cutoff)
{
    fresh();
    splfm_set(&s, SPLFM_WT_POS, 1);
    splfm_set(&s, SPLFM_FM_AMOUNT, 0);
    splfm_set(&s, SPLFM_LFO_AMOUNT, 0);
    splfm_set(&s, SPLFM_RES, 0);
    splfm_set(&s, SPLFM_CUTOFF, cutoff);
    splfm_set(&s, SPLFM_SUSTAIN, 1);
}
static void test_mod(void)
{
    static float x[44100], y[44100];
    uint32_t i, k;
    double early, late;

    /* MOD ENV -> CUTOFF: the pluck opens the filter, then closes it */
    saw_patch(250);
    splfm_set(&s, SPLFM_MENV_DEST, SPLFM_MT_CUTOFF);
    splfm_set(&s, SPLFM_MENV_AMT, 1);
    splfm_set(&s, SPLFM_MENV_DECAY, 0.15f);
    splfm_set(&s, SPLFM_MENV_SUSTAIN, 0);
    splfm_note_on(&s, 60, 1);
    render_mono(x, 22016);
    early = hi_lo(x + 512), late = hi_lo(x + 17000);
    CHECK(early > 20 * late, "MOD ENV -> CUTOFF: early %g, late %g", early, late);

    /* released with the note: sustain full, a short release */
    saw_patch(250);
    splfm_set(&s, SPLFM_MENV_AMT, 1);
    splfm_set(&s, SPLFM_MENV_SUSTAIN, 1);
    splfm_set(&s, SPLFM_MENV_RELEASE, 0.03f);
    splfm_set(&s, SPLFM_RELEASE, 1);
    splfm_note_on(&s, 60, 1);
    render_mono(x, 8192);
    early = hi_lo(x + 6000);
    splfm_note_off(&s, 60);
    render_mono(x, 8192);
    late = hi_lo(x + 6000);
    CHECK(early > 20 * late, "MOD ENV release: held %g, released %g", early, late);

    /* the matrix: LFO -> PITCH, 12 semitones up and down */
    saw_patch(12000);
    splfm_set(&s, SPLFM_LFO_RATE, 1);
    splfm_set(&s, SPLFM_MOD_SRC(3), 2);
    splfm_set(&s, SPLFM_MOD_DEST(3), SPLFM_MT_PITCH);
    splfm_set(&s, SPLFM_MOD_AMT(3), 0.5f);
    splfm_note_on(&s, 60, 1);
    render_mono(x, 44032);
    {
        uint32_t up = crossings(x + 11025 - 2048, 4096), dn = crossings(x + 33075 - 2048, 4096);
        CHECK(up > 3 * dn && up < 5 * dn, "LFO -> PITCH: %u crossings at the top, %u at the bottom", up, dn);
    }

    /* a source of OFF, or an amount of 0, is no route: the same to the bit */
    for (k = 0; k < 2; k++) {
        saw_patch(2000);
        splfm_set(&s, SPLFM_VOICES, 1);
        splfm_set(&s, SPLFM_UNISON, 3);
        if (k) {
            splfm_set(&s, SPLFM_MOD_SRC(0), 0);
            splfm_set(&s, SPLFM_MOD_DEST(0), SPLFM_MT_PITCH);
            splfm_set(&s, SPLFM_MOD_AMT(0), 1);
            splfm_set(&s, SPLFM_MOD_SRC(1), 2);
            splfm_set(&s, SPLFM_MOD_AMT(1), 0);
            splfm_set(&s, SPLFM_MENV_AMT, 0);
        }
        splfm_note_on(&s, 60, 1);
        splfm_note_on(&s, 64, 1);
        render_mono(k ? y : x, 8192);
    }
    for (i = 0; i < 8192u && x[i] == y[i]; i++)
        ;
    CHECK(i == 8192u, "unused routes change the sound (sample %u)", i);

    /* everything at once: every target from both sources at full, POLY 4 x 4: bounded, and quiet again after */
    saw_patch(3000);
    splfm_set(&s, SPLFM_VOICES, 1);
    splfm_set(&s, SPLFM_UNISON, 4);
    splfm_set(&s, SPLFM_WARP, 2);
    splfm_set(&s, SPLFM_SUB_LEVEL, 0.5f);
    splfm_set(&s, SPLFM_NOISE_LEVEL, 0.3f);
    splfm_set(&s, SPLFM_LFO_RATE, 7);
    splfm_set(&s, SPLFM_LFO_SHAPE, 3);
    splfm_set(&s, SPLFM_MENV_AMT, -1);
    for (k = 0; k < SPLFM_MOD_SLOTS; k++) {
        splfm_set(&s, SPLFM_MOD_SRC(k), (float)(1 + k % 2));
        splfm_set(&s, SPLFM_MOD_DEST(k), (float)((k * 3 + 1) % SPLFM_NMT));
        splfm_set(&s, SPLFM_MOD_AMT(k), k % 3 ? 1.0f : -1.0f);
    }
    for (k = 0; k < 4; k++)
        splfm_note_on(&s, 48 + 7 * (int32_t)k, 1);
    {
        float peak = 0, tail = 0;
        for (k = 0; k < 40; k++) {
            uint32_t j;
            splfm_set(&s, SPLFM_MOD_DEST(k % SPLFM_MOD_SLOTS), (float)(k % SPLFM_NMT));
            if (k == 20)
                splfm_all_off(&s);
            render_mono(x, 4096);
            for (j = 0; j < 4096u; j++) {
                CHECK(is_finite(x[j]), "every route: sample %u of %u is %g", j, k, x[j]);
                if (fabsf(x[j]) > (k < 30 ? peak : tail)) {
                    if (k < 30) peak = fabsf(x[j]); else tail = fabsf(x[j]);
                }
            }
        }
        CHECK(peak < 4.0f, "every route: peak %g", peak);
        CHECK(tail < 1e-3f, "every route: still sounding after all off (%g)", tail);
    }
}

/* tempo sync and LFO 2 */
static double phase_of(uint32_t ph) { return (double)ph / 4294967296.0; }
static void test_lfo2(void)
{
    static float x[44100], y[44100];
    uint32_t i, up, dn;
    /* sync: LFO 1 at 1/4 and 120 BPM is 2 Hz (a quarter second is half a cycle), playing or not; 1/8D at 60 BPM 4/3 Hz */
    for (i = 0; i < 2; i++) {
        fresh();
        splfm_set(&s, SPLFM_LFO_RATE, 7);
        splfm_set(&s, SPLFM_LFO_SYNC, 9);   /* 1/4 */
        if (i)
            splfm_note_on(&s, 60, 1);
        render_mono(x, 11008);
        CHECK(fabs(phase_of(s.lfo_phase) - 2.0 * 11008 / SR) < 1e-4, "LFO 1 sync (%s): phase %g, not %g",
              i ? "playing" : "idle", phase_of(s.lfo_phase), 2.0 * 11008 / SR);
    }
    fresh();
    splfm_set(&s, SPLFM_LFO_SYNC, 7);   /* 1/8D: 0.75 beat */
    splfm_set(&s, SPLFM_BPM, 60);
    render_mono(x, 11008);
    CHECK(fabs(phase_of(s.lfo_phase) - 11008 / SR / 0.75) < 1e-4, "LFO 1 1/8D at 60 BPM: phase %g", phase_of(s.lfo_phase));

    /* LFO 2: a square to PITCH, 1 Hz: up an octave for half a second, down for the next. RETRIG starts each note at
     * the top; FREE runs on (a note 0.6 s in starts in the low half) */
    for (i = 0; i < 2; i++) {
        saw_patch(12000);
        splfm_set(&s, SPLFM_LFO2_SHAPE, 2);
        splfm_set(&s, SPLFM_LFO2_RATE, 1);
        splfm_set(&s, SPLFM_LFO2_MODE, (float)i);
        splfm_set(&s, SPLFM_LFO2_DEST, SPLFM_MT_PITCH);
        splfm_set(&s, SPLFM_LFO2_AMT, 0.5f);
        splfm_note_on(&s, 60, 1);
        render_mono(x, 26496);           /* 0.6 s */
        up = crossings(x + 2048, 4096), dn = crossings(x + 22300, 4096);
        CHECK(up > 3 * dn, "LFO 2 square: %u crossings high, %u low", up, dn);
        splfm_note_off(&s, 60);
        render_mono(y, 44032);           /* (released: the voice ends) */
        splfm_note_on(&s, 60, 1);
        render_mono(x, 8192);
        dn = crossings(x + 1024, 4096);
        if (i == 0)
            CHECK(dn > up / 3, "RETRIG: the next note does not start at the top (%u crossings, %u at the top)", dn, up);
        else
            CHECK(dn < up / 3, "FREE: the next note restarted (%u crossings, %u at the top)", dn, up);
    }

    /* LFO 2 in a matrix slot is its own route: the same to the bit */
    for (i = 0; i < 2; i++) {
        saw_patch(2000);
        splfm_set(&s, SPLFM_LFO2_SYNC, 6);   /* 1/8 */
        splfm_set(&s, SPLFM_LFO2_SHAPE, 1);
        if (i) {
            splfm_set(&s, SPLFM_MOD_SRC(5), 3);
            splfm_set(&s, SPLFM_MOD_DEST(5), SPLFM_MT_CUTOFF);
            splfm_set(&s, SPLFM_MOD_AMT(5), 0.4f);
        } else {
            splfm_set(&s, SPLFM_LFO2_DEST, SPLFM_MT_CUTOFF);
            splfm_set(&s, SPLFM_LFO2_AMT, 0.4f);
        }
        splfm_note_on(&s, 55, 1);
        render_mono(i ? y : x, 22016);
    }
    for (i = 0; i < 22016u && x[i] == y[i]; i++)
        ;
    CHECK(i == 22016u, "LFO 2 in a slot differs from its own route (sample %u)", i);
    {
        double a = 0, b = 0;
        for (i = 0; i < 22016u; i++)
            a += fabs(x[i]);
        saw_patch(2000);
        splfm_note_on(&s, 55, 1);
        render_mono(y, 22016);
        for (i = 0; i < 22016u; i++)
            b += fabs(x[i] - y[i]);
        CHECK(b > 0.05 * a, "LFO 2 -> CUTOFF changes nothing (%g of %g)", b, a);
    }
}

/* glide: a note an octave up starts at the last note's pitch and rises to its own */
static void glide_run(int32_t mode, int32_t voices, int hold, uint32_t *early, uint32_t *late)
{
    static float x[44100];
    saw_patch(12000);
    splfm_set(&s, SPLFM_VOICES, (float)voices);
    splfm_set(&s, SPLFM_RELEASE, 0.01f);
    splfm_set(&s, SPLFM_GLIDE_MODE, (float)mode);
    splfm_set(&s, SPLFM_GLIDE_TIME, 0.3f);
    splfm_note_on(&s, 48, 1);
    render_mono(x, 8192);
    if (!hold) {                         /* (let go first: no key held when the next note comes) */
        splfm_note_off(&s, 48);
        render_mono(x, 4096);
    }
    splfm_note_on(&s, 60, 1);
    if (hold && voices)                  /* (POLY: the first note quiet, so only the gliding one is measured) */
        splfm_note_off(&s, 48);
    render_mono(x, 30720);               /* 0.7 s */
    *early = crossings(x + 256, 2048);
    *late = crossings(x + 26000, 2048);
}
static void test_glide(void)
{
    uint32_t e, l;
    glide_run(0, 0, 1, &e, &l);
    CHECK(e * 10 > l * 9, "glide OFF glides (%u crossings early, %u late)", e, l);
    glide_run(1, 0, 0, &e, &l);
    CHECK(e * 10 < l * 7, "glide ALWAYS, MONO: no glide (%u crossings early, %u late)", e, l);
    glide_run(2, 0, 0, &e, &l);
    CHECK(e * 10 > l * 9, "glide LEGATO glides with no key held (%u early, %u late)", e, l);
    glide_run(2, 0, 1, &e, &l);
    CHECK(e * 10 < l * 7, "glide LEGATO, a key held: no glide (%u early, %u late)", e, l);
    glide_run(1, 1, 1, &e, &l);
    CHECK(e * 10 < l * 7, "glide ALWAYS, POLY: no glide (%u early, %u late)", e, l);
    glide_run(1, 2, 0, &e, &l);
    CHECK(e * 10 < l * 7, "glide ALWAYS, ECO: no glide (%u early, %u late)", e, l);
    /* it arrives: 0.7 s into a 0.3 s glide, the note is on its pitch (an octave up: twice the crossings of 48) */
    glide_run(0, 0, 0, &e, &l);
    {
        uint32_t l0 = l;
        glide_run(1, 0, 0, &e, &l);
        CHECK(l + 2 >= l0 && l <= l0 + 2, "glide does not arrive (%u crossings, %u without glide)", l, l0);
    }
}

/* chorus, reverb, OTT and the synced delay (through splfm_process: after the fx) */
static double energy(const float *x, uint32_t n)
{
    double e = 0;
    uint32_t i;
    for (i = 0; i < n; i++)
        e += (double)x[i] * x[i];
    return e;
}
static void fx_patch(void)
{
    saw_patch(4000);
    splfm_set(&s, SPLFM_MIX, 0);         /* (the delay out of the way) */
    splfm_set(&s, SPLFM_RELEASE, 0.01f);
}
static void test_fx(void)
{
    static float l[44100], r[44100], l2[44100], r2[44100];
    double e0, e1;
    uint32_t i, k;

    /* chorus: a mono patch comes out wide; off, left and right are the same to the bit */
    for (k = 0; k < 2; k++) {
        fx_patch();
        splfm_set(&s, SPLFM_CHORUS_MIX, k ? 1.0f : 0.0f);
        splfm_note_on(&s, 57, 1);
        splfm_process(&s, l, r, 22016);
        for (i = 0; i < 22016u; i++)
            l2[i] = l[i] - r[i];
        e0 = energy(l2 + 16384, 4096), e1 = energy(l + 16384, 4096);   /* (the delay's wet faded out by then) */
        if (k)
            CHECK(e0 > 0.02 * e1, "chorus: no width (side %g of %g)", e0, e1);
        else
            CHECK(e0 < 1e-12 * e1, "chorus off: left and right differ (%g of %g)", e0, e1);
    }

    /* reverb: a short note leaves a tail; without it, silence */
    for (k = 0; k < 2; k++) {
        fx_patch();
        splfm_set(&s, SPLFM_REVERB_MIX, k ? 0.8f : 0.0f);
        splfm_set(&s, SPLFM_REVERB_SIZE, 0.7f);
        splfm_note_on(&s, 60, 1);
        splfm_process(&s, l, r, 4096);
        splfm_note_off(&s, 60);
        splfm_process(&s, l, r, 44032);
        e0 = energy(l + 22016, 8192) + energy(r + 22016, 8192);
        if (k) {
            CHECK(e0 > 1e-3, "reverb: no tail half a second on (%g)", e0);
            for (i = 0; i < 44032u; i++)
                l2[i] = l[i] - r[i];
            CHECK(energy(l2 + 8192, 16384) > 0.1 * energy(l + 8192, 16384), "reverb: its tail is not stereo");
        } else {
            CHECK(e0 < 1e-12, "reverb off: a tail (%g)", e0);
        }
    }
    /* the largest size: bounded, and it dies away */
    fx_patch();
    splfm_set(&s, SPLFM_REVERB_MIX, 1);
    splfm_set(&s, SPLFM_REVERB_SIZE, 1);
    for (k = 0; k < 4; k++)
        splfm_note_on(&s, 48 + 5 * (int32_t)k, 1);
    splfm_process(&s, l, r, 22016);
    splfm_all_off(&s);
    {
        float peak = 0;
        double first = 0, last = 0;
        for (k = 0; k < 16; k++) {
            splfm_process(&s, l, r, 44032);
            for (i = 0; i < 44032u; i++) {
                CHECK(is_finite(l[i]) && is_finite(r[i]), "reverb: non-finite at second %u", k);
                if (fabsf(l[i]) > peak) peak = fabsf(l[i]);
            }
            if (k == 0) first = energy(l, 44032);
            if (k == 15) last = energy(l, 44032);
        }
        CHECK(peak < 4.0f, "reverb: peak %g", peak);
        CHECK(last < 1e-6 * first, "reverb at full size does not die away (%g, then %g)", first, last);
    }
    /* switched off and on again, it starts from silence (the old tail gone) */
    splfm_set(&s, SPLFM_REVERB_MIX, 0);
    splfm_process(&s, l, r, 16384);
    splfm_set(&s, SPLFM_REVERB_MIX, 1);
    splfm_process(&s, l, r, 4096);
    CHECK(energy(l, 4096) < 1e-9, "reverb back on: an old tail (%g)", energy(l, 4096));

    /* OTT: a quiet note comes up, and the gap between quiet and loud at least halves */
    for (k = 0; k < 2; k++) {
        double q, ld;
        fx_patch();
        splfm_set(&s, SPLFM_OTT, k ? 1.0f : 0.0f);
        splfm_note_on(&s, 57, 0.15f);
        splfm_process(&s, l, r, 22016);
        q = energy(l + 8192, 8192);
        fx_patch();
        splfm_set(&s, SPLFM_OTT, k ? 1.0f : 0.0f);
        splfm_note_on(&s, 57, 1);
        splfm_process(&s, l2, r2, 22016);
        ld = energy(l2 + 8192, 8192);
        if (k) {
            CHECK(q > 1.3 * e0 && ld / q < 0.5 * (e1 / e0), "OTT: quiet x%g, loud x%g (the gap %g, was %g)", q / e0,
                  ld / e1, ld / q, e1 / e0);
        } else {
            e0 = q, e1 = ld;
        }
    }

    /* the delay's sync: 1/8 at 120 BPM is 0.25 s; 1/2 (1 s) halved to 0.5 s; 4 BARS (8 s) halved to 0.5 s */
    {
        static const int32_t v[3] = {6, 12, 16};
        static const float want[3] = {0.25f, 0.5f, 0.5f};
        for (k = 0; k < 3; k++) {
            fx_patch();
            splfm_set(&s, SPLFM_DELAY_SYNC, (float)v[k]);
            splfm_process(&s, l, r, 44032);
            CHECK(fabsf(s.d_time - want[k] * SR) < 2.0f, "delay sync %d: %g samples, not %g", v[k], s.d_time,
                  want[k] * SR);
        }
    }
}

/* the player: the arp on its clock (a sample at a time, so each note's start is exact) */
static uint32_t arp_run(uint32_t samples, int32_t *notes, uint32_t *at, uint32_t max, uint32_t *offs)
{
    static float l[1], r[1];
    uint32_t i, n = 0, prev_on = 0;
    int32_t prev = -1;
    for (i = 0; i < samples; i++) {
        splfm_process(&s, l, r, 1);
        if (s.pl.cur >= 0 && (s.pl.cur != prev || !prev_on)) {
            if (n < max)
                notes[n] = s.pl.cur, at[n] = i;
            n++;
        }
        if (offs && prev_on && s.pl.cur < 0 && n && n <= max)
            offs[n - 1u] = i;
        prev_on = s.pl.cur >= 0;
        prev = s.pl.cur;
    }
    return n;
}
static void arp_patch(void)
{
    fresh();
    splfm_set(&s, SPLFM_VOICES, 1);
    splfm_arp(&s, 1);
}
static uint32_t seq_run(uint32_t samples, int32_t *notes, uint32_t *at, uint32_t max, uint32_t *offs)
{
    static float l[1], r[1];
    uint32_t i, n = 0, prev_on = 0;
    for (i = 0; i < samples; i++) {
        int32_t was = s.sq.cur;
        splfm_process(&s, l, r, 1);
        if (s.sq.cur >= 0 && (!prev_on || s.sq.cur != was)) {
            if (n < max)
                notes[n] = s.sq.cur, at[n] = i;
            n++;
        }
        if (offs && prev_on && s.sq.cur < 0 && n && n <= max)
            offs[n - 1u] = i;
        prev_on = s.sq.cur >= 0;
    }
    return n;
}
static void test_seq(void)
{
    int32_t nt[32];
    uint32_t at[32], off[32], n, i;
    const double step = 44100.0 * 60 / 120 / 4;   /* a 16th at 120 BPM */

    /* four steps: a note, a rest, an accented note, a note; 16ths from step 1 when started, the gate 0.8 */
    fresh();
    splfm_seq_step(&s, 0, 60, 0), splfm_seq_step(&s, 1, -1, 0), splfm_seq_step(&s, 2, 67, 1), splfm_seq_step(&s, 3, 63, 0);
    splfm_seq_len(&s, 4);
    splfm_seq_run(&s, 1);
    n = seq_run((uint32_t)(step * 8.5), nt, at, 32, off);
    CHECK(n == 7 && nt[0] == 60 && nt[1] == 67 && nt[2] == 63 && nt[3] == 60 && nt[4] == 67, "SEQ order: %u notes, %d %d %d %d",
          n, nt[0], nt[1], nt[2], nt[3]);
    CHECK(at[0] == 0 && fabs((double)at[1] - 2 * step) <= 1.0 && fabs((double)at[3] - 4 * step) <= 1.0,
          "SEQ timing: %u %u %u", at[0], at[1], at[3]);
    CHECK(fabs((double)(off[0] - at[0]) - 0.8 * step) <= 1.0, "SEQ gate: %u", off[0] - at[0]);
    CHECK(s.sq.shown >= 0 && s.sq.shown < 4, "SEQ playhead %d", s.sq.shown);
    /* stopped: its note ends, nothing more plays */
    splfm_seq_run(&s, 0);
    CHECK(s.sq.cur < 0 && s.sq.shown < 0, "SEQ stop");
    n = seq_run((uint32_t)(step * 4), nt, at, 32, NULL);
    CHECK(n == 0, "SEQ plays after stop (%u)", n);
    /* swing: step 2 (the off-beat 16th) a third of a 16th late at 0.5 */
    fresh();
    for (i = 0; i < 4; i++)
        splfm_seq_step(&s, i, 60 + (int32_t)i, 0);
    splfm_seq_len(&s, 4);
    splfm_set(&s, SPLFM_SWING, 0.5f);
    splfm_seq_run(&s, 1);
    n = seq_run((uint32_t)(step * 4), nt, at, 32, NULL);
    CHECK(n >= 3 && fabs((double)at[1] - step * (1.0 + 1.0 / 3.0)) <= 1.0 && fabs((double)at[2] - 2 * step) <= 1.0,
          "SEQ swing: %u %u", at[1], at[2]);
    /* with the arp: one clock (the arp's notes and the steps on the same 16ths, the arp's chord not reset) */
    fresh();
    splfm_set(&s, SPLFM_VOICES, 1);
    splfm_seq_step(&s, 0, 72, 0);
    splfm_seq_len(&s, 1);
    splfm_seq_run(&s, 1);
    splfm_arp(&s, 1);
    {
        static float l[1], r[1];
        uint32_t k, arp_at = 0, seen = 0;
        for (k = 0; k < (uint32_t)(step * 2.5); k++)
            splfm_process(&s, l, r, 1);
        splfm_key(&s, 48, 1, 1);         /* mid-pattern: the arp waits for the clock's next 16th */
        for (k = 0; k < (uint32_t)step && !seen; k++) {
            splfm_process(&s, l, r, 1);
            if (s.pl.cur == 48)
                seen = 1, arp_at = k;
        }
        CHECK(seen && fabs((double)arp_at - 0.5 * step) <= 2.0, "ARP with SEQ: %u, not %g", arp_at, 0.5 * step);
    }
    /* all off (a preset change): the step's note goes, the pattern plays on */
    splfm_all_off(&s);
    CHECK(s.sq.on && s.sq.cur < 0, "SEQ after all off");
    /* the scale: MIN on D, the nearest at or below; CHROM unchanged */
    fresh();
    CHECK(splfm_snap(&s, 61) == 61, "CHROM snap");
    splfm_set(&s, SPLFM_SCALE, 0), splfm_set(&s, SPLFM_ROOT, 2);
    CHECK(splfm_snap(&s, 62) == 62 && splfm_snap(&s, 63) == 62 && splfm_snap(&s, 65) == 65 && splfm_snap(&s, 66) == 65 &&
          splfm_snap(&s, 61) == 60 && splfm_snap(&s, 1) == 0, "MIN D snap: %d %d %d %d", splfm_snap(&s, 63), splfm_snap(&s, 66),
          splfm_snap(&s, 61), splfm_snap(&s, 1));
    splfm_set(&s, SPLFM_SCALE, 1), splfm_set(&s, SPLFM_ROOT, 0);   /* PENT on C: C Eb F G Bb */
    CHECK(splfm_snap(&s, 62) == 60 && splfm_snap(&s, 64) == 63 && splfm_snap(&s, 71) == 70, "PENT snap");
}
static void test_ext(void)
{
    static float l[1], r[1];
    const float len = 44100.0f * 60 / 100 / 24;   /* an outside clock at 100 BPM (this core's tempo: 120) */
    uint32_t i, k, at[8], n = 0, fed = 0;
    fresh();
    for (i = 0; i < 4; i++)
        splfm_seq_step(&s, i, 60 + (int32_t)i, 0);
    splfm_seq_len(&s, 4);
    splfm_ext(&s, 1);
    splfm_seq_run(&s, 1);
    /* ticks fed a block ahead, each where it falls (37 samples into its block): the steps on every 6th, to the sample */
    for (k = 0; k < (uint32_t)(len * 30); k += 128) {
        while (fed * len < (float)(k + 128)) {
            splfm_ext_tick(&s, fed * len - (float)k + 37.0f, len);
            fed++;
        }
        for (i = 0; i < 128; i++) {
            int32_t was = s.sq.cur;
            splfm_process(&s, l, r, 1);
            if (s.sq.cur >= 0 && s.sq.cur != was && n < 8)
                at[n++] = k + i;
        }
    }
    CHECK(n >= 5, "EXT steps: %u", n);
    for (i = 0; i < n && i < 5; i++)
        CHECK(fabs((double)at[i] - (double)(i * 6u * len + 37.0f)) <= 1.0, "EXT step %u at %u, not %g", i, at[i],
              (double)(i * 6u * len + 37.0f));
    /* the gate from the measured length, not the tempo */
    CHECK(fabs((double)s.sq.off_in) <= 0.8 * 6 * len + 1, "EXT gate %g", (double)s.sq.off_in);
    /* no ticks: nothing steps */
    {
        int32_t shown = s.sq.shown;
        for (k = 0; k < (uint32_t)(len * 12); k++)
            splfm_process(&s, l, r, 1);
        CHECK(s.sq.shown == shown, "EXT stepped with no ticks");
    }
    /* the tempo's clock again: on from where it was, at once */
    splfm_ext(&s, 0);
    {
        int32_t shown = s.sq.shown;
        for (k = 0; k < (uint32_t)(len * 7); k++)
            splfm_process(&s, l, r, 1);
        CHECK(s.sq.shown != shown, "EXT off: no step");
    }
    /* swing: the off-beat 16th's tick late by a third of a 16th at 0.5 */
    fresh();
    for (i = 0; i < 2; i++)
        splfm_seq_step(&s, i, 60 + (int32_t)i, 0);
    splfm_seq_len(&s, 2);
    splfm_set(&s, SPLFM_SWING, 0.5f);
    splfm_ext(&s, 1);
    splfm_seq_run(&s, 1);
    n = 0, fed = 0;
    for (k = 0; k < (uint32_t)(len * 10); k += 128) {
        while (fed * len < (float)(k + 128)) {
            splfm_ext_tick(&s, fed * len - (float)k, len);
            fed++;
        }
        for (i = 0; i < 128; i++) {
            int32_t was = s.sq.cur;
            splfm_process(&s, l, r, 1);
            if (s.sq.cur >= 0 && s.sq.cur != was && n < 8)
                at[n++] = k + i;
        }
    }
    CHECK(n >= 2 && fabs((double)at[1] - (6.0 + 2.0) * len) <= 1.0, "EXT swing: %u, not %g", n >= 2 ? at[1] : 0, 8.0 * len);
}
static void test_arp(void)
{
    int32_t nt[32];
    uint32_t at[32], off[32], n, i;
    const double step = 44100.0 * 60 / 120 / 4;   /* a 16th at 120 BPM: 5512.5 samples */

    /* UP at 1/16: the chord in turn, a 16th apart; each note 0.8 of a step long */
    arp_patch();
    splfm_key(&s, 67, 1, 1), splfm_key(&s, 60, 1, 1), splfm_key(&s, 64, 1, 1);
    n = arp_run(30000, nt, at, 32, off);
    CHECK(n >= 5 && nt[0] == 60 && nt[1] == 64 && nt[2] == 67 && nt[3] == 60, "ARP UP: %d %d %d %d", nt[0], nt[1],
          nt[2], nt[3]);
    for (i = 1; i < 5; i++)
        CHECK(fabs((double)at[i] - step * i) <= 1.0, "ARP UP: note %u at %u, not %g", i, at[i], step * i);
    CHECK(fabs((double)(off[0] - at[0]) - 0.8 * step) <= 1.0, "ARP gate: %u samples, not %g", off[0] - at[0], 0.8 * step);

    /* DOWN; UP-DOWN over 2 octaves (no repeated ends) */
    arp_patch();
    splfm_set(&s, SPLFM_ARP_MODE, 1);
    splfm_key(&s, 60, 1, 1), splfm_key(&s, 64, 1, 1);
    n = arp_run(12000, nt, at, 32, 0);
    CHECK(nt[0] == 64 && nt[1] == 60 && nt[2] == 64, "ARP DOWN: %d %d %d", nt[0], nt[1], nt[2]);
    arp_patch();
    splfm_set(&s, SPLFM_ARP_MODE, 2);
    splfm_set(&s, SPLFM_ARP_OCT, 2);
    splfm_key(&s, 60, 1, 1), splfm_key(&s, 64, 1, 1);
    n = arp_run(40000, nt, at, 32, 0);
    {
        static const int32_t want[7] = {60, 64, 72, 76, 72, 64, 60};
        for (i = 0; i < 7; i++)
            CHECK(nt[i] == want[i], "ARP UP-DN 2 oct: note %u is %d, not %d", i, nt[i], want[i]);
    }

    /* swing at 0.5: the off-beat 16th two thirds of the way into the 8th (the Lab's) */
    arp_patch();
    splfm_set(&s, SPLFM_SWING, 0.5f);
    splfm_key(&s, 60, 1, 1);
    splfm_set(&s, SPLFM_ARP_GATE, 0.5f);
    n = arp_run(24000, nt, at, 32, 0);
    CHECK(fabs((double)at[1] - 2.0 / 3.0 * 2 * step) <= 1.0 && fabs((double)at[2] - 2 * step) <= 1.0,
          "swing: 16ths at %u, %u, not %g, %g", at[1], at[2], 4.0 / 3.0 * step, 2 * step);

    /* ON: letting go stops it; LATCH: it plays on, and a new chord replaces the old */
    arp_patch();
    splfm_key(&s, 60, 1, 1);
    arp_run(3000, nt, at, 32, 0);
    splfm_key(&s, 60, 0, 0);
    n = arp_run(20000, nt, at, 32, 0);
    CHECK(n == 0, "ARP ON: plays on after the keys are up (%u notes)", n);
    arp_patch();
    splfm_arp(&s, 2);
    splfm_key(&s, 60, 1, 1), splfm_key(&s, 64, 1, 1);
    arp_run(3000, nt, at, 32, 0);
    splfm_key(&s, 60, 0, 0), splfm_key(&s, 64, 0, 0);
    n = arp_run(20000, nt, at, 32, 0);
    CHECK(n >= 3, "LATCH: stops when the keys are up (%u notes)", n);
    splfm_key(&s, 70, 1, 1);
    splfm_key(&s, 70, 0, 0);
    n = arp_run(20000, nt, at, 32, 0);
    CHECK(n >= 3 && nt[0] == 70 && nt[1] == 70 && nt[2] == 70, "LATCH: the new chord does not replace the old");

    /* off with keys still down: they sound again as plain notes; all off clears the arp's chord */
    arp_patch();
    splfm_key(&s, 60, 1, 1), splfm_key(&s, 67, 1, 1);
    arp_run(2000, nt, at, 32, 0);
    splfm_arp(&s, 0);
    CHECK(s.nheld == 2u && s.pl.cur < 0, "ARP off: %u notes held, the arp's %d", s.nheld, s.pl.cur);
    splfm_arp(&s, 2);
    splfm_all_off(&s);
    n = arp_run(20000, nt, at, 32, 0);
    CHECK(n == 0, "all off: the arp plays on (%u notes)", n);
}

static void test_visual_snapshot(void)
{
    splfm_viz_t v;
    float l[128], r[128], guide, expect;
    uint32_t i, last;
    fresh();
    splfm_set(&s, SPLFM_VOICES, 2);
    splfm_set(&s, SPLFM_LFO_RATE, 20);
    splfm_set(&s, SPLFM_LFO2_RATE, 12);
    splfm_set(&s, SPLFM_WARP, 1);
    splfm_set(&s, SPLFM_WARP_AMT, 0.8f);
    splfm_set(&s, SPLFM_RELEASE, 0.005f);
    splfm_note_on(&s, 84, 1);
    splfm_process(&s, l, r, 128);
    splfm_viz_read(&s, &v);
    last = v.last;
    CHECK(v.on != 0 && v.voice[last].age == s.v[last].age, "visual onset identity");
    CHECK(v.lfo1_rate == 20.0f && v.lfo2_rate == 12.0f, "visual actual LFO rates");
    CHECK(v.voice[last].warp == 1 && v.voice[last].wk > 1.0f && v.voice[last].mip > 0, "effective warp/mip");
    CHECK(v.voice[last].carrier_phase >= 0.0f && v.voice[last].carrier_phase <= 1.0f, "carrier phase bounds");
    guide = v.voice[last].guide;
    for (i = 0; i < 1000u; i++) {
        splfm_process(&s, l, r, 128);
        splfm_viz_read(&s, &v);
        expect = guide + v.voice[last].freq * 128.0f / (SR * 256.0f);
        expect -= (float)(uint32_t)expect;
        CHECK(fabsf(v.voice[last].guide - expect) < 0.00001f, "guide follows audio clock, not UI");
        CHECK(is_finite(v.lfo1_value) && v.lfo1 >= 0 && v.lfo1 <= 1, "finite LFO data");
        guide = v.voice[last].guide;
    }
    splfm_note_on(&s, 60, 1);
    splfm_process(&s, l, r, 128);
    splfm_viz_read(&s, &v);
    CHECK(v.last != last && (v.on & (1u << last)), "poly voice identities");
    splfm_all_off(&s);
    for (i=0;i<100;i++) splfm_process(&s,l,r,128);
    splfm_viz_read(&s,&v);
    CHECK(v.on == 0, "visual release clears mask");
}

int main(void)
{
    splfm_tables(wt, pool.scratch);
    test_tables();
    test_params();
    test_delay();
    test_drive();
    test_limit();
    test_fuzz();
    test_determinism();
    test_denormals();
    test_fx_exact();
    test_poly();
    test_sub_noise();
    test_bank();
    test_filter();
    test_mod();
    test_lfo2();
    test_glide();
    test_fx();
    test_arp();
    test_seq();
    test_ext();
    test_visual_snapshot();
    printf("core: %d/%d checks passed\n", checks - fails, checks);
    return fails ? 1 : 0;
}
