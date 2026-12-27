/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 SPLNTR (splntrAVdesigns) */
/* The fx as F2a shipped them (splfm_core.c at 7319bd1), frozen as a reference model: the drive with tanh computed
 * for every sample of its 2x oversampler, the delay read with a while and a modulo. splfm-core's fx may get faster
 * (a curve table, a cheaper read); core_test.c holds their output to this model's on every preset. Not built into
 * the firmware. */
#include "fx_exact.h"
#include "fastmath.h"

static const float HB[16] = {
    -1.258541307e-04f, 1.064443005e-03f, -3.772257231e-03f, 9.803523146e-03f, -2.159067148e-02f, 4.398647160e-02f,
    -9.308523723e-02f, 3.137195823e-01f, 3.137195823e-01f, -9.308523723e-02f, 4.398647160e-02f, -2.159067148e-02f,
    9.803523146e-03f, -3.772257231e-03f, 1.064443005e-03f, -1.258541307e-04f};
static const float DELAY_TIMES[4] = {0.125f, 0.25f, 0.375f, 0.5f};
static const float FEEDBACKS[4] = {0.2f, 0.35f, 0.5f, 0.7f};
#define DL_SCALE 8192.0f

static int32_t iround(float v) { return (int32_t)(v < 0.0f ? v - 0.5f : v + 0.5f); }

static void targets(const fxe_t *s, float *drive, float *dry, float *wet, float *fb, float *dt)
{
    *drive = 1.0f / (1.0f + s->drive * 0.9f);
    *dry = 1.0f - s->mix * 0.35f;
    *wet = s->mix * 0.9f;
    *fb = FEEDBACKS[iround(fm_clampf(s->feedback, 0, 3))];
    *dt = DELAY_TIMES[iround(fm_clampf(s->delay_time, 0, 3))] * s->sr;
}

void fxe_init(fxe_t *s, float sr, float drive, float mix, float delay_time, float feedback)
{
    uint32_t i;
    unsigned char *b = (unsigned char *)s;
    for (i = 0; i < sizeof *s; i++)
        b[i] = 0;
    s->sr = sr;
    s->drive = drive;
    s->mix = mix;
    s->delay_time = delay_time;
    s->feedback = feedback;
    s->k = 1.0f + drive * 24.0f;
    s->norm = 1.0f / fm_tanhf(s->k);
    s->dlen = FXE_DLEN;
    targets(s, &s->g_drive, &s->g_dry, &s->g_wet, &s->g_fb, &s->d_time);
}

void fxe_params(fxe_t *s, float drive, float mix, float delay_time, float feedback)
{
    s->drive = drive;
    s->mix = mix;
    s->delay_time = delay_time;
    s->feedback = feedback;
    s->k = 1.0f + drive * 24.0f;
    s->norm = 1.0f / fm_tanhf(s->k);
}

static float shape(const fxe_t *s, float x)
{
    x = fm_clampf(x, -1.0f, 1.0f);
    return fm_tanhf(s->k * x) * s->norm;
}

static float drive(fxe_t *s, float x)
{
    float *xh = s->up_z, *w0 = s->dn_z, *w1 = s->dn_z + 16;
    uint32_t i0 = s->up_i, m;
    float y0 = 0.0f, y1, d = 0.0f;
    xh[i0] = x;
    for (m = 0; m < 16u; m++)
        y0 += HB[m] * xh[(i0 - m) & 15u];
    y0 *= 2.0f;
    y1 = xh[(i0 - 7u) & 15u];
    w0[i0] = shape(s, y0);
    w1[i0] = shape(s, y1);
    for (m = 0; m < 16u; m++)
        d += HB[m] * w0[(i0 - m) & 15u];
    d += 0.5f * w1[(i0 - 8u) & 15u];
    s->up_i = (i0 + 1u) & 15u;
    return d;
}

static float dl_read(const int16_t *b, uint32_t len, uint32_t pos, float dt)
{
    float r = (float)pos - dt;
    int32_t i;
    float fr;
    while (r < 0.0f)
        r += (float)len;
    i = (int32_t)r;
    fr = r - (float)i;
    {
        float a = b[i], c = b[(uint32_t)(i + 1) % len];
        return (a + (c - a) * fr) * (1.0f / DL_SCALE);
    }
}

static int16_t dl_word(float v)
{
    v = fm_clampf(v * DL_SCALE, -32767.0f, 32767.0f);
    return (int16_t)iround(v);
}

static void glide(float *v, float t, float c)
{
    float nv = *v + (t - *v) * c;
    *v = nv == *v ? t : nv;
}

void fxe_process(fxe_t *s, const float *mono, float *l, float *r, uint32_t n)
{
    uint32_t i;
    float t_drive, t_dry, t_wet, t_fb, t_dt;
    float cg = 1.0f - fm_expf(-1.0f / (0.02f * s->sr)), ct = 1.0f - fm_expf(-1.0f / (0.05f * s->sr));
    targets(s, &t_drive, &t_dry, &t_wet, &t_fb, &t_dt);
    for (i = 0; i < n; i++) {
        float x, yl, yr;
        glide(&s->g_drive, t_drive, cg);
        glide(&s->g_dry, t_dry, cg);
        glide(&s->g_wet, t_wet, cg);
        glide(&s->g_fb, t_fb, cg);
        glide(&s->d_time, t_dt, ct);
        x = mono[i];
        if (x < 1e-20f && x > -1e-20f)
            x = 0.0f;
        x = drive(s, x) * s->g_drive;
        yl = dl_read(s->dl, s->dlen, s->dpos, s->d_time);
        yr = dl_read(s->dr, s->dlen, s->dpos, s->d_time);
        s->dl[s->dpos] = dl_word(x + s->g_fb * yr);
        s->dr[s->dpos] = dl_word(s->g_fb * yl);
        s->dpos = s->dpos + 1u < s->dlen ? s->dpos + 1u : 0u;
        l[i] = (x * s->g_dry + yl * s->g_wet) * 0.9f;
        r[i] = (x * s->g_dry + yr * s->g_wet) * 0.9f;
    }
}
