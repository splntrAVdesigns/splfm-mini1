/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 SPLNTR (splntrAVdesigns) */
/* splfm-core as WebAssembly for the SPLNTR Lab's AudioWorklet (splntr-web public/lab/splfm-wasm-processor.js):
 * the device build (512-sample int16 tables, float, fastmath), so /lab plays what the FM-1 plays. The voice only:
 * the website keeps its native drive and delay nodes for now (engine.ts), as with the JS voice. No libc, no imports:
 * tools/build_wasm.sh builds it with clang --target=wasm32.
 *
 * The worklet calls, per 128-frame block: begin(), then render(n) for each span between its timed events, reading
 * n floats from out(). Parameters by index, in SPLFM_PARAMS order (params.ts's). */
#include "splfm_core.h"

#define EXPORT(name) __attribute__((export_name(name)))

void *memset(void *d, int c, unsigned long n)   /* (clang emits calls to it for zeroing loops) */
{
    unsigned char *p = d;
    while (n--)
        *p++ = (unsigned char)c;
    return d;
}

#define MAX_SR 96000u
static splfm_wt_t wt[SPLFM_WT_LEN];
static union {
    float scratch[SPLFM_TABLES_SCRATCH];
    int16_t d[2][SPLFM_DELAY_LEN(MAX_SR)];
} dly;
static int16_t rvb[SPLFM_REVERB_LEN(MAX_SR)];   /* the reverb's lines, for the highest rate */
static splfm_t syn;
static float buf[SPLFM_BLOCK];
static int tables_built;

EXPORT("init") int w_init(float sr)       /* 0, or -1 for a rate it has no room for */
{
    if (!(sr >= 8000.0f && sr <= (float)MAX_SR))
        return -1;
    if (!tables_built) {
        splfm_tables(wt, dly.scratch);
        tables_built = 1;
    }
    splfm_init(&syn, sr, wt, dly.d[0], dly.d[1]);
    splfm_reverb_mem(&syn, rvb, SPLFM_REVERB_LEN(MAX_SR));
    return 0;
}
EXPORT("nparams") int w_nparams(void) { return SPLFM_NPARAM; }
EXPORT("set") void w_set(int id, float v) { splfm_set(&syn, (uint32_t)id, v); }
EXPORT("note_on") void w_note_on(int n, float vel) { splfm_note_on(&syn, n, vel); }
EXPORT("note_off") void w_note_off(int n) { splfm_note_off(&syn, n); }
EXPORT("all_off") void w_all_off(void) { splfm_all_off(&syn); }
EXPORT("bend") void w_bend(float st) { splfm_bend(&syn, st); }
EXPORT("begin") void w_begin(void) { splfm_voice_begin(&syn); }
EXPORT("render") void w_render(int n)     /* n frames (1..128) into out() */
{
    static float tscratch[SPLFM_TABLES_SCRATCH];   /* (a table to build: here, between renders; the voices faded) */
    if (n > 0 && n <= (int)SPLFM_BLOCK)
        splfm_voice_render(&syn, buf, (uint32_t)n);
    if (splfm_table_wanted(&syn) >= 0) {
        uint32_t t = (uint32_t)splfm_table_wanted(&syn);
        splfm_table_build(wt, tscratch, t);
        splfm_table_done(&syn, t);
    }
}
EXPORT("out") float *w_out(void) { return buf; }
EXPORT("state_ok") int w_state_ok(void)   /* the recursive state is finite (the tests' latch check) */
{
    union { float f; uint32_t u; } a, b;
    a.f = (float)syn.v[0].f[0];
    b.f = (float)syn.v[0].f[1];
    return (a.u & 0x7F800000u) != 0x7F800000u && (b.u & 0x7F800000u) != 0x7F800000u;
}
