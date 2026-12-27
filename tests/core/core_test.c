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

static void fresh(void) { splfm_init(&s, SR, wt, pool.d[0], pool.d[1]); }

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
            bad += !normal_or_zero(s.env) + !normal_or_zero(s.mod_env) + !normal_or_zero(s.ic1) + !normal_or_zero(s.ic2);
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
    printf("core: %d/%d checks passed\n", checks - fails, checks);
    return fails ? 1 : 0;
}
