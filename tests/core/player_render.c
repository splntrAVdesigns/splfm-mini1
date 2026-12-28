/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 SPLNTR (splntrAVdesigns) */
/* The player's scenarios (the sequencer, the arp, both, swing, tempo), rendered by the native core for
 * tests/core/wasm_player.mjs, which plays the same to the Lab's WebAssembly build and wants the same samples.
 * Writes raw float32 mono to stdout: each scenario's 400 blocks of 128, in order. Keep in step with wasm_player.mjs.
 * `fx`: at 44.1 kHz with the FX up (chorus, reverb, OTT, delay, drive), each block through splfm_fx and the FM-1's
 * limiter as app.c does, written as the block's left then its right (the Lab's fx() export). */
#include <string.h>
#include <stdio.h>
#include "splfm_core.h"
static splfm_wt_t wt[SPLFM_WT_LEN];
static union { float sc[SPLFM_TABLES_SCRATCH]; int16_t d[2][SPLFM_DELAY_LEN(48000)]; } pool;
static int16_t rvb[SPLFM_REVERB_LEN(48000)];
static splfm_t s;
static float buf[SPLFM_BLOCK], tsc[SPLFM_TABLES_SCRATCH], fl[SPLFM_BLOCK], fr[SPLFM_BLOCK];
static uint32_t pid(const char *id)
{
    uint32_t i;
    for (i = 0; i < SPLFM_NPARAM; i++)
        if (!strcmp(SPLFM_PARAMS[i].id, id))
            return i;
    return 0;
}
int main(int argc, char **argv)
{
    int c, b, i;
    int fx = argc > 1 && !strcmp(argv[1], "fx");
    float sr = argc > 1 && !fx ? 48000.0f : 44100.0f;
    splfm_tables(wt, pool.sc);
    for (c = 0; c < 8; c++) {
        splfm_init(&s, sr, wt, pool.d[0], pool.d[1]);
        splfm_reverb_mem(&s, rvb, SPLFM_REVERB_LEN(48000));
        splfm_patch(&s, SPLFM_PRESETS[c % 10].v);
        for (i = 0; i < 16; i++)
            splfm_seq_step(&s, (uint32_t)i, (i * 3 + c) % 4 ? 48 + (i * 5 + c) % 19 : -1, i % 4 == 0);
        splfm_seq_len(&s, (uint32_t)(16 - c));
        splfm_set(&s, SPLFM_BPM, 100.0f + 9.0f * (float)c);
        splfm_set(&s, SPLFM_SWING, (float)(c % 3) * 0.25f);
        splfm_set(&s, SPLFM_ARP_MODE, (float)(c % 4));
        splfm_set(&s, SPLFM_ARP_RATE, (float)(c % 6));
        if (fx) {
            splfm_set(&s, pid("chorusMix"), 0.15f * (float)(c % 5));
            splfm_set(&s, pid("reverbMix"), 0.12f * (float)((c + 2) % 6));
            splfm_set(&s, pid("reverbSize"), 0.2f + 0.1f * (float)c);
            splfm_set(&s, pid("ott"), 0.14f * (float)c);
            splfm_set(&s, pid("mix"), 0.4f);
            splfm_set(&s, pid("drive"), 0.1f * (float)c);
            splfm_set(&s, pid("delaySync"), (float)(c % 3) * 4.0f);
        }
        if (c != 1)
            splfm_seq_run(&s, 1);
        if (c & 1) {
            splfm_arp(&s, c == 5 ? 2 : 1);
            splfm_key(&s, 60, 0.8f, 1), splfm_key(&s, 63, 0.7f, 1), splfm_key(&s, 67, 0.9f, 1);
        }
        for (b = 0; b < 400; b++) {
            if (b == 200 && (c & 1))
                splfm_key(&s, 60, 0, 0), splfm_key(&s, 63, 0, 0), splfm_key(&s, 67, 0, 0);
            if (b == 330)
                splfm_seq_run(&s, 0);
            splfm_play(&s, buf, SPLFM_BLOCK);
            if (splfm_table_wanted(&s) >= 0) {
                uint32_t t = (uint32_t)splfm_table_wanted(&s);
                splfm_table_build(wt, tsc, t);
                splfm_table_done(&s, t);
            }
            if (fx) {
                splfm_fx(&s, buf, fl, fr, SPLFM_BLOCK);
                splfm_limit(&s, fl, fr, SPLFM_BLOCK, 0.98f);
                fwrite(fl, 4, SPLFM_BLOCK, stdout);
                fwrite(fr, 4, SPLFM_BLOCK, stdout);
            } else
                fwrite(buf, 4, SPLFM_BLOCK, stdout);
        }
    }
    return 0;
}
