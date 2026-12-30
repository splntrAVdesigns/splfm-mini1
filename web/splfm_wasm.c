/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 SPLNTR (splntrAVdesigns) */
/* splfm-core as WebAssembly for the SPLNTR Lab's AudioWorklet (splntr-web public/lab/splfm-wasm-processor.js):
 * the device build (512-sample int16 tables, float, fastmath), so /lab plays what the FM-1 plays. The voice only:
 * the website keeps its native drive and delay nodes for now (engine.ts), as with the JS voice. No libc, no imports:
 * tools/build_wasm.sh builds it with clang --target=wasm32.
 *
 * The worklet calls, per 128-frame block: begin(), then render(n) for each span between its timed events, reading
 * n floats from out(). Parameters by index, in SPLFM_PARAMS order (params.ts's 24 first; param_id(i) names each).
 *
 * The player (F4: the FM-1's arp and sequencer, so the Lab plays patterns as the FM-1 does): key() for notes
 * through the arp, arp(), seq_step() / seq_len() / seq_run(), then play(n) for the whole block instead of
 * begin() and render() (the block in spans between the clock's events, to the sample). Its state for the page:
 * seq_shown() (the step played last, -1 none), seq_cur() and arp_cur() (the notes sounding, -1 none).
 *
 * The FX (F3 part 3: the Lab hears what the FM-1 plays): the worklet copies the block's mono voice into blk(), then
 * fx(n) runs the FM-1's chain on it (drive, chorus, delay, reverb, OTT, then the FM-1's safety limiter at 0.98, as
 * app.c does) into outl() and outr(). */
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
static float buf[SPLFM_BLOCK], blk[SPLFM_BLOCK], fl[SPLFM_BLOCK], fr[SPLFM_BLOCK];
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
static void build_wanted(void)           /* a table to build: here, between renders (the voices faded) */
{
    static float tscratch[SPLFM_TABLES_SCRATCH];
    if (splfm_table_wanted(&syn) >= 0) {
        uint32_t t = (uint32_t)splfm_table_wanted(&syn);
        splfm_table_build(wt, tscratch, t);
        splfm_table_done(&syn, t);
    }
}
EXPORT("render") void w_render(int n)     /* n frames (1..128) into out() */
{
    if (n > 0 && n <= (int)SPLFM_BLOCK)
        splfm_voice_render(&syn, buf, (uint32_t)n);
    build_wanted();
}
/* The wavetable screen (the Lab): a table's real frames, from its own instance (never the one that plays: building a
 * table replaces the one in memory). table_build(id) builds table id (0..15, as SPLFM_TABLE), frame(f) copies frame f
 * (0..31) of its least band-limited level into a float buffer of wt_size() samples and returns it (the table's own
 * scale: the screen normalises it). */
static float fbuf[SPLFM_WT_SIZE];
EXPORT("wt_size") int w_wt_size(void) { return (int)SPLFM_WT_SIZE; }
EXPORT("table_build") void w_table_build(int id)
{
    static float tscratch[SPLFM_TABLES_SCRATCH];
    if (id >= 0 && id < (int)SPLFM_NTABLES)
        splfm_table_build(wt, tscratch, (uint32_t)id);
}
EXPORT("frame") float *w_frame(int f)
{
    uint32_t i, k = (uint32_t)(f < 0 ? 0 : f >= (int)SPLFM_WT_FRAMES ? (int)SPLFM_WT_FRAMES - 1 : f);
    const splfm_wt_t *src = wt + k * (SPLFM_WT_SIZE + 1u);
    for (i = 0; i < SPLFM_WT_SIZE; i++)
        fbuf[i] = (float)src[i];
    return fbuf;
}
/* The three band-limited levels used by the oscillator, without altering playback memory. */
EXPORT("frame_mip") float *w_frame_mip(int f, int mip)
{
    uint32_t i, k = (uint32_t)(f < 0 ? 0 : f >= (int)SPLFM_WT_FRAMES ? (int)SPLFM_WT_FRAMES - 1 : f);
    uint32_t m = (uint32_t)(mip < 0 ? 0 : mip >= (int)SPLFM_WT_MIPS ? (int)SPLFM_WT_MIPS - 1 : mip);
    const splfm_wt_t *src = wt + (m * SPLFM_WT_FRAMES + k) * (SPLFM_WT_SIZE + 1u);
    for (i = 0; i < SPLFM_WT_SIZE; i++)
        fbuf[i] = (float)src[i];
    return fbuf;
}
EXPORT("param_id") const char *w_param_id(int i)   /* parameter i's id ("bpm"), a NUL-ended string in memory; 0 past the end */
{
    return i >= 0 && i < (int)SPLFM_NPARAM ? SPLFM_PARAMS[i].id : 0;
}
EXPORT("preset") void w_preset(int i)   /* the Lab's preset i (0..9), every parameter (the tests') */
{
    if (i >= 0 && i < 10)
        splfm_patch(&syn, SPLFM_PRESETS[i].v);
}
EXPORT("key") void w_key(int n, float vel, int down) { splfm_key(&syn, n, vel, down); }
EXPORT("arp") void w_arp(int state) { splfm_arp(&syn, state); }   /* 0 off, 1 on, 2 latch */
EXPORT("seq_step") void w_seq_step(int i, int note, int acc)   /* note -1: a rest */
{
    if (i >= 0)
        splfm_seq_step(&syn, (uint32_t)i, note, acc);
}
EXPORT("seq_len") void w_seq_len(int len) { splfm_seq_len(&syn, len < 1 ? 1u : (uint32_t)len); }
EXPORT("seq_run") void w_seq_run(int on) { splfm_seq_run(&syn, on); }
/* an outside clock (MIDI clock, 24 a beat; the Lab's CLOCK IN): ext(1), then each tick with ext_tick, `at` frames into
 * the next play() block and `len` its length in frames (0: not known yet); ext(0): the tempo's clock again */
EXPORT("ext") void w_ext(int on) { splfm_ext(&syn, on); }
EXPORT("ext_tick") void w_ext_tick(float at, float len) { splfm_ext_tick(&syn, at, len); }
EXPORT("play") void w_play(int n)         /* the whole block (n frames, 1..128) with the player, into out() */
{
    if (n > 0 && n <= (int)SPLFM_BLOCK)
        splfm_play(&syn, buf, (uint32_t)n);
    build_wanted();
}
EXPORT("seq_shown") int w_seq_shown(void) { return syn.sq.on ? syn.sq.shown : -1; }
EXPORT("seq_cur") int w_seq_cur(void) { return syn.sq.cur; }
EXPORT("arp_cur") int w_arp_cur(void) { return syn.pl.cur; }
/* the screens' view (the FM-1's live pages, for the Lab's): 64 floats, filled when asked (the worklet asks about 30
 * times a second). 0 the voices sounding (bit k: voice k), 1 the newest voice, 2 its pitch (Hz), 3 LFO 1's phase,
 * 4 LFO 2's (FREE), then each voice k at 8 + 7k: its WT POS as it plays, its FM index as it plays, its amp envelope,
 * its stage (0 idle, 1 attack, 2 decay/sustain, 3 release), its MOD ENV, its MOD ENV's stage, its LFO 2's phase */
static float viz[64];
static float cycles(splfm_phase_t p) { return (float)p * 2.3283064e-10f; }   /* (2^-32: the device's phase) */
EXPORT("viz") float *w_viz(void)
{
    uint32_t k;
    viz[0] = (float)syn.viz.on;
    viz[1] = (float)syn.last;
    viz[2] = splfm_freq(&syn);
    viz[3] = cycles(syn.lfo_phase);
    viz[4] = cycles(syn.l2_phase);
    for (k = 0; k < SPLFM_MAX_VOICES; k++) {
        const splfm_voice_t *v = &syn.v[k];
        float *o = viz + 8u + 7u * k;
        o[0] = syn.viz.wt[k];
        o[1] = syn.viz.index[k];
        o[2] = (float)v->env;
        o[3] = (float)v->stage;
        o[4] = (float)v->menv;
        o[5] = (float)v->mstage;
        o[6] = cycles(v->l2_phase);
    }
    return viz;
}
/* v2 retains the first 64 fields; 5..7 are table and actual LFO rates.
 * 64+9k: warp factor, feedback, frequency, voice age (24 bits), slowed guide,
 * actual carrier phase, actual LFO2 value, warp mode and mip level.
 * 136..137: actual global LFO values (including sample-and-hold). */
static float viz2[138];
EXPORT("viz_mask") int w_viz_mask(void) { return (int)syn.viz.on; }
EXPORT("viz_age") int w_viz_age(void) { return (int)(syn.v[syn.last % SPLFM_MAX_VOICES].age & 0xffffffu); }
EXPORT("viz2") float *w_viz2(void)
{
    splfm_viz_t v;
    uint32_t k;
    splfm_viz_read(&syn, &v);
    viz2[0] = (float)v.on;
    viz2[1] = (float)v.last;
    viz2[2] = splfm_freq(&syn);
    viz2[3] = v.lfo1;
    viz2[4] = v.lfo2;
    viz2[5] = (float)v.table;
    viz2[6] = v.lfo1_rate;
    viz2[7] = v.lfo2_rate;
    for (k = 0; k < SPLFM_MAX_VOICES; k++) {
        float *o = viz2 + 8u + 7u*k, *x = viz2 + 64u + 9u*k;
        o[0] = v.voice[k].wt; o[1] = v.voice[k].index; o[2] = v.voice[k].env;
        o[3] = (float)v.voice[k].stage; o[4] = v.voice[k].menv;
        o[5] = (float)v.voice[k].mstage; o[6] = v.voice[k].l2;
        x[0] = v.voice[k].wk; x[1] = v.voice[k].fb; x[2] = v.voice[k].freq;
        x[3] = (float)(v.voice[k].age & 0xffffffu); x[4] = v.voice[k].guide;
        x[5] = v.voice[k].carrier_phase; x[6] = v.voice[k].l2_value;
        x[7] = (float)v.voice[k].warp; x[8] = (float)v.voice[k].mip;
    }
    viz2[136] = v.lfo1_value; viz2[137] = v.lfo2_value;
    return viz2;
}
EXPORT("out") float *w_out(void) { return buf; }
EXPORT("blk") float *w_blk(void) { return blk; }     /* the block's mono voice, for fx() */
EXPORT("outl") float *w_outl(void) { return fl; }
EXPORT("outr") float *w_outr(void) { return fr; }
EXPORT("fx") void w_fx(int n)             /* blk()'s n frames through the FM-1's FX and limiter, into outl() / outr() */
{
    if (n > 0 && n <= (int)SPLFM_BLOCK) {
        splfm_fx(&syn, blk, fl, fr, (uint32_t)n);
        splfm_limit(&syn, fl, fr, (uint32_t)n, 0.98f);
    }
}
EXPORT("state_ok") int w_state_ok(void)   /* the recursive state is finite (the tests' latch check) */
{
    union { float f; uint32_t u; } a, b;
    a.f = (float)syn.v[0].f[0];
    b.f = (float)syn.v[0].f[1];
    return (a.u & 0x7F800000u) != 0x7F800000u && (b.u & 0x7F800000u) != 0x7F800000u;
}
