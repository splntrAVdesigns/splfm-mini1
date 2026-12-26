/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 SPLNTR (splntrAVdesigns) */
/* Plays a scenario through splfm-core and writes the samples (float32, little-endian) to stdout: what
 * tests/core/golden.mjs compares against the JS voice. One command a line, the same as golden.mjs plays to JS:
 *   p ID VALUE        a parameter (ID as in params.ts)
 *   on NOTE VEL       note on;  off NOTE;  all;  bend SEMITONES
 *   at OFFSET         the next on/off lands OFFSET frames into the next block (a timed event, split as the worklet does)
 *   run BLOCKS        render BLOCKS blocks of 128 frames
 * Usage: splfm_render voice|fx < scenario   (voice: the mono voice only; fx: stereo L R interleaved, through the fx) */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "splfm_core.h"

static splfm_wt_t wt[SPLFM_WT_LEN];
static float scratch[SPLFM_TABLES_SCRATCH];
static int16_t dl[SPLFM_DELAY_LEN(48000)], dr[SPLFM_DELAY_LEN(48000)];

static int param_id(const char *id)
{
    int i;
    for (i = 0; i < SPLFM_NPARAM; i++)
        if (!strcmp(SPLFM_PARAMS[i].id, id))
            return i;
    return -1;
}

int main(int argc, char **argv)
{
    static splfm_t s;
    char line[256];
    int fx = argc > 1 && !strcmp(argv[1], "fx");
    float sr = argc > 2 ? (float)atof(argv[2]) : 48000.0f;
    long at = -1;
    char pend[64] = "";
    double pn = 0, pv = 0;
    splfm_tables(wt, scratch);
    splfm_init(&s, sr, wt, dl, dr);
    while (fgets(line, sizeof line, stdin)) {
        char cmd[32], a[64] = "";
        double v = 0, w = 0;
        int n = sscanf(line, "%31s %63s %lf %lf", cmd, a, &v, &w);
        if (n < 1)
            continue;
        if (!strcmp(cmd, "p")) {
            int id = param_id(a);
            if (id < 0) {
                fprintf(stderr, "unknown param %s\n", a);
                return 2;
            }
            splfm_set(&s, (uint32_t)id, (float)atof(line + 2 + strlen(a) + 1));
        } else if (!strcmp(cmd, "at")) {
            at = atol(a);
        } else if ((!strcmp(cmd, "on") || !strcmp(cmd, "off")) && at >= 0) {
            strcpy(pend, cmd);          /* timed: applied inside the next block */
            pn = atof(a);
            pv = v;
            if (n < 3)
                pv = 1;
        } else if (!strcmp(cmd, "on")) {
            splfm_note_on(&s, (int32_t)atof(a), n >= 3 ? (float)v : 1.0f);
        } else if (!strcmp(cmd, "off")) {
            splfm_note_off(&s, (int32_t)atof(a));
        } else if (!strcmp(cmd, "all")) {
            splfm_all_off(&s);
        } else if (!strcmp(cmd, "bend")) {
            splfm_bend(&s, (float)atof(a));
        } else if (!strcmp(cmd, "run")) {
            long b, blocks = atol(a);
            for (b = 0; b < blocks; b++) {
                float mono[SPLFM_BLOCK], l[SPLFM_BLOCK], r[SPLFM_BLOCK], lr[2 * SPLFM_BLOCK];
                uint32_t i;
                splfm_voice_begin(&s);
                if (pend[0] && at < (long)SPLFM_BLOCK) {
                    uint32_t off = (uint32_t)at;
                    splfm_voice_render(&s, mono, off);
                    if (!strcmp(pend, "on"))
                        splfm_note_on(&s, (int32_t)pn, (float)pv);
                    else
                        splfm_note_off(&s, (int32_t)pn);
                    splfm_voice_render(&s, mono + off, SPLFM_BLOCK - off);
                    pend[0] = 0;
                    at = -1;
                } else {
                    splfm_voice_render(&s, mono, SPLFM_BLOCK);
                }
                if (!fx) {
                    fwrite(mono, sizeof(float), SPLFM_BLOCK, stdout);
                    continue;
                }
                splfm_fx(&s, mono, l, r, SPLFM_BLOCK);
                for (i = 0; i < SPLFM_BLOCK; i++) {
                    lr[2 * i] = l[i];
                    lr[2 * i + 1] = r[i];
                }
                fwrite(lr, sizeof(float), 2 * SPLFM_BLOCK, stdout);
            }
        } else {
            fprintf(stderr, "unknown command %s\n", cmd);
            return 2;
        }
    }
    return 0;
}
