/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 SPLNTR (splntrAVdesigns) */
/* The F2a fx, frozen as a reference model for the tests (fx_exact.c). 44.1 kHz only. */
#pragma once
#include <stdint.h>

#define FXE_DLEN (44100u / 2u + 4u)
typedef struct {
    float sr, drive, mix, delay_time, feedback;
    float k, norm;
    float g_drive, g_dry, g_wet, g_fb, d_time;
    float up_z[16], dn_z[32];
    uint32_t up_i, dpos, dlen;
    int16_t dl[FXE_DLEN], dr[FXE_DLEN];
} fxe_t;

void fxe_init(fxe_t *s, float sr, float drive, float mix, float delay_time, float feedback);
void fxe_params(fxe_t *s, float drive, float mix, float delay_time, float feedback);   /* new targets: they glide */
void fxe_process(fxe_t *s, const float *mono, float *l, float *r, uint32_t n);
