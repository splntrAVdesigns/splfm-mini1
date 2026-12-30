/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 SPLNTR (splntrAVdesigns) */
/* splfm-core: the SPLFM synth engine in portable C99, shared by the FM-1 firmware (app/), the browser emulator and
 * (Phase F2a, next PR) the SPLNTR Lab website's AudioWorklet through WebAssembly.
 *
 * This is a 1:1 port of SPLFM Mini as it runs on splntr-microtools.com/lab today:
 *   voice  public/lab/splfm-processor.js (mono wavetable + 2-op phase-mod FM, TPT SVF low-pass, ADSR, LFO)
 *   fx     src/lib/lab/splfm/engine.ts   (drive: WaveShaper tanh 2x oversampled, ping-pong delay, output gain)
 * with the same parameters (src/lib/lab/splfm/params.ts, same ids in the same order as the share-URL) and the same
 * per-128-frame control rate, so a patch sounds the same in both. Differences, all deliberate:
 *   - wavetables are 512 samples int16 (the browser's: 1024 float32), so they fit the FM-1's buffer pool (98 KB);
 *     tests/core/ measures the difference against the JS voice (it is below hearing: see tests/core/README.md);
 *   - single-precision float throughout (the FM-1's FPU), fm1-base's fastmath.h in place of libm;
 *   - the S&H LFO draws from a seeded xorshift32 (the browser: Math.random), so renders are repeatable;
 *   - Phase F2b adds what the website has not got yet (SPLFM_VOICES on): POLY and ECO, and unison with stereo
 *     spread; their defaults are the website's mono voice, unchanged;
 *   - the drive is tanh computed per sample (the browser interpolates a 1024-point tanh curve) with a 2x
 *     half-band oversampler of its own; the delay line is int16 with 4x headroom.
 *
 * No allocation, no globals, no platform headers: the caller owns the state and the buffers (on the FM-1 the big
 * ones live in the PLAT_POOL RAM region). Not thread-safe: set parameters and notes between render calls (the FM-1
 * app does it in the audio interrupt, from a queue). */
#pragma once
#include <stdint.h>

#define SPLFM_MOD_SLOTS 8u
#define SPLFM_BLOCK 128u                 /* the control rate: smoothing and pitch run once per 128 frames, as in the browser */

/* SPLFM_REF: the reference build (tests/core): the browser's 1024-sample float tables, double state and libm, so
 * it renders what the JS voice renders (to float rounding). The device and the emulator build without it. */
#ifdef SPLFM_REF
#define SPLFM_WT_SIZE 1024u
#define SPLFM_WT_FLOAT 1
typedef double splfm_real;
typedef double splfm_phase_t;            /* [0, 1), as the JS */
#else
typedef float splfm_real;
typedef uint32_t splfm_phase_t;          /* [0, 1) in 32 bits: wraps exactly, and a float accumulator would drift in
                                          * pitch (its rounding at 0.5 is ~3e-6 of a high note's step) */
#endif

/* the wavetables: FRAMES frames morphing sine -> triangle -> saw, in MIPS band-limited levels */
#ifndef SPLFM_WT_SIZE
#define SPLFM_WT_SIZE 512u               /* samples per cycle (power of two) */
#endif
#define SPLFM_WT_FRAMES 32u
#define SPLFM_WT_MIPS 3u
#ifdef SPLFM_WT_FLOAT                    /* the reference build (tests): float tables */
typedef float splfm_wt_t;
#else
typedef int16_t splfm_wt_t;
#endif
#define SPLFM_WT_LEN (SPLFM_WT_MIPS * SPLFM_WT_FRAMES * (SPLFM_WT_SIZE + 1u))   /* elements (each frame has a guard sample) */

/* the reverb's lines (a plate, run at half the rate): int16, lent with splfm_reverb_mem; without them, no reverb */
#define SPLFM_REVERB_LEN(sr) ((uint32_t)(sr) * 38u / 100u + 640u)
#define SPLFM_CHORUS_LEN 1024u
/* the delay line: up to SPLFM_DELAY_MAX_S seconds, int16 (4x headroom), one per channel */
#define SPLFM_DELAY_MAX_S 0.5f
#define SPLFM_DELAY_LEN(sr) ((uint32_t)(sr) / 2u + 4u)   /* sr an integer (a constant expression: an array's size) */

/* the parameters: the website's ids, in its order (params.ts PARAMS, the share-URL's order) */
enum {
    SPLFM_WT_POS, SPLFM_SEMI, SPLFM_FINE, SPLFM_LEVEL, SPLFM_OCTAVE, SPLFM_RETRIG,
    SPLFM_RATIO, SPLFM_FM_AMOUNT, SPLFM_FM_FEEDBACK, SPLFM_OP_ENV,
    SPLFM_ATTACK, SPLFM_DECAY, SPLFM_SUSTAIN, SPLFM_RELEASE,
    SPLFM_LFO_RATE, SPLFM_LFO_AMOUNT, SPLFM_LFO_DEST, SPLFM_LFO_SHAPE,
    SPLFM_CUTOFF, SPLFM_RES, SPLFM_DRIVE, SPLFM_MIX, SPLFM_DELAY_TIME, SPLFM_FEEDBACK,
    /* Phase F2b, after the website's 24 (a 24-value patch leaves them at their defaults: mono, one voice, as /lab) */
    SPLFM_VOICES,                        /* 0 MONO (legato, last note), 1 POLY (4 notes), 2 ECO (8 notes, no unison) */
    SPLFM_UNISON,                        /* 1..7 detuned copies of each note's carrier */
    SPLFM_DETUNE,                        /* 0..1: the copies' spread in pitch, up to +-50 cents */
    SPLFM_SPREAD,                        /* 0..1: their spread across the stereo field */
    SPLFM_SUB_LEVEL,                     /* 0..1: a sub oscillator under the note (one a note, in the middle) */
    SPLFM_SUB_OCT,                       /* -2..-1 octaves */
    SPLFM_SUB_SHAPE,                     /* 0 sine, 1 square */
    SPLFM_NOISE_LEVEL,                   /* 0..1: noise, through the note's envelope */
    SPLFM_NOISE_COLOR,                   /* 0..1: white to dark (a low-pass on it, 18 kHz down to 200 Hz) */
    SPLFM_NOISE_TRACK,                   /* 0..1: how far that low-pass follows the note's pitch */
    SPLFM_TABLE,                         /* 0..SPLFM_NTABLES-1: the wavetable (0 the website's, sine > tri > saw) */
    SPLFM_WARP,                          /* 0 off, 1 sync, 2 bend+, 3 bend-: the carrier's phase warped */
    SPLFM_WARP_AMT,                      /* 0..1 */
    SPLFM_FILTER_TYPE,                   /* 0 LP12 (the website's), 1 LP24, 2 BP, 3 HP, 4 NOTCH */
    SPLFM_FILTER_DRIVE,                  /* 0..1: saturation into the filter */
    SPLFM_KEY_TRACK,                     /* 0..1: how far the cutoff follows the note (1: an octave an octave, from C4) */
    /* the MOD ENV: an ADSR of each note's own, with a route of its own (ENV pressed twice) */
    SPLFM_MENV_ATTACK, SPLFM_MENV_DECAY, SPLFM_MENV_SUSTAIN, SPLFM_MENV_RELEASE,
    SPLFM_MENV_DEST,                     /* a target (SPLFM_MT_*) */
    SPLFM_MENV_AMT,                      /* -1..1 (0: off) */
    /* the mod matrix (LFO pressed twice): SPLFM_MOD_SLOTS slots of source, target, amount from here */
    SPLFM_MOD_BASE,
    /* tempo sync (0 free: the RATE; 1..SPLFM_NSYNC-1 a note value at the patch's BPM) and LFO 2 */
    SPLFM_LFO_SYNC = SPLFM_MOD_BASE + 3 * SPLFM_MOD_SLOTS,   /* LFO 1's */
    SPLFM_LFO2_RATE, SPLFM_LFO2_SHAPE, SPLFM_LFO2_SYNC,
    SPLFM_LFO2_MODE,                     /* 0 RETRIG (each note's own, from its note-on), 1 FREE (one for all) */
    SPLFM_LFO2_DEST, SPLFM_LFO2_AMT,     /* its own route, as the MOD ENV's */
    SPLFM_BPM,                           /* 40..240: the synced LFOs' tempo (MIDI clock's in F4) */
    SPLFM_GLIDE_MODE,                    /* 0 OFF, 1 ALWAYS, 2 LEGATO (only while another key is held); every mode */
    SPLFM_GLIDE_TIME,                    /* 0.005..2 s: from the last note's pitch (98 % of the way in this time) */
    /* the fx after the website's: drive -> CHORUS -> delay -> REVERB -> OTT -> (the FM-1's limiter). All 0: off */
    SPLFM_CHORUS_MIX, SPLFM_CHORUS_RATE, SPLFM_REVERB_MIX, SPLFM_REVERB_SIZE, SPLFM_OTT,
    SPLFM_DELAY_SYNC,                    /* 0: DELAY TIME's; else a note value at BPM (one over 0.5 s: halved till it fits) */
    /* the clock and the arp (the FM-1 keeps these and SPLFM_BPM as global settings: a preset does not change them) */
    SPLFM_SWING,                         /* 0..0.5: the off-beat 16th pushed back by up to a third of a 16th (the Lab's) */
    SPLFM_ARP_MODE,                      /* 0 UP, 1 DOWN, 2 UP-DOWN, 3 RANDOM */
    SPLFM_ARP_RATE,                      /* 0..5: 1/4, 1/8, 1/8T, 1/16, 1/16T, 1/32 (the Lab's) */
    SPLFM_ARP_OCT,                       /* 1..4 octaves */
    SPLFM_ARP_GATE,                      /* 0.05..1 of a step */
    SPLFM_MIDI_CH,                       /* 0 OMNI, 1..16 (the host's: the engine does not read it) */
    SPLFM_SCALE,                         /* 0..5: the Lab's MIN, PENT, MAJ, DOR, PHR, CHROM (CHROM: no lock; splfm_snap) */
    SPLFM_ROOT,                          /* 0..11: the scale's root, C .. B */
    SPLFM_SYNC,                          /* 0 INT, 1 OUT (sends MIDI clock), 2 IN (follows one): the host's, not the engine's */
    SPLFM_NPARAM
};
#define SPLFM_NSYNC 17u
#define SPLFM_STEPS 16u
extern const char *const SPLFM_SYNC_NAMES[SPLFM_NSYNC];  /* "OFF", "1/32", "1/16T", .. "4 BARS" */
#define SPLFM_MOD_SRC(i) (SPLFM_MOD_BASE + 3u * (uint32_t)(i))       /* 0 off, 1 MOD ENV, 2 LFO 1, 3 LFO 2 */
#define SPLFM_MOD_DEST(i) (SPLFM_MOD_BASE + 3u * (uint32_t)(i) + 1u) /* a target */
#define SPLFM_MOD_AMT(i) (SPLFM_MOD_BASE + 3u * (uint32_t)(i) + 2u)  /* -1..1 */
/* the modulation targets: each note's own, once a 128-frame block (the LFO's control rate). Full amount moves:
 * PITCH 24 semitones, CUTOFF 7 octaves, LEVEL to silence or double; the others their knob's whole range */
enum {
    SPLFM_MT_PITCH, SPLFM_MT_WT_POS, SPLFM_MT_FM_AMT, SPLFM_MT_FM_FB, SPLFM_MT_CUTOFF, SPLFM_MT_RES, SPLFM_MT_LEVEL,
    SPLFM_MT_WARP, SPLFM_MT_SUB, SPLFM_MT_NOISE, SPLFM_NMT
};
#define SPLFM_NMSRC 4u
extern const char *const SPLFM_MT_NAMES[SPLFM_NMT];       /* "PITCH" .. */
extern const char *const SPLFM_MSRC_NAMES[SPLFM_NMSRC];   /* "OFF", "MOD ENV", "LFO 1", "LFO 2" */

typedef struct {
    const char *id;                      /* the website's id ("wtPos") */
    float min, max, def;
    float step;                          /* 0: continuous */
} splfm_param_t;
extern const splfm_param_t SPLFM_PARAMS[SPLFM_NPARAM];

typedef struct {
    const char *name;
    float v[SPLFM_NPARAM];
} splfm_patch_t;
#define SPLFM_NWEB 24u                   /* the website's parameters (the share-URL's): the first 24 */
#define SPLFM_NPRESETS 10u
extern const splfm_patch_t SPLFM_PRESETS[SPLFM_NPRESETS];   /* presets.ts, in its order ("Init" first) */
#define SPLFM_NTEMPLATES 3u
extern const splfm_patch_t SPLFM_TEMPLATES[SPLFM_NTEMPLATES];   /* the device's starting points: Init Poly, Init
                                                                  * Unison, Init Eco (the 128-preset library's INIT bank) */

#define SPLFM_MAX_HELD 32u               /* held notes remembered for last-note priority */
#define SPLFM_DRIVE_N 1024u              /* the drive curve's segments (power of two) */
#define SPLFM_MAX_VOICES 8u              /* ECO's 8 */
#define SPLFM_MAX_UNISON 7u

/* a note's voice: its envelopes, its modulator, its carrier's unison copies, its sub and noise, and its own filter
 * (its cutoff can follow its note) */
typedef struct {
    int32_t note;
    float vel;
    int32_t stage;                       /* 0 idle, 1 attack, 2 decay/sustain, 3 release */
    int32_t gate;                        /* its key is down (POLY, ECO) */
    uint32_t age;                        /* when it was started (the oldest is stolen first) */
    splfm_real freq, mod_prev, env, mod_env;
    splfm_phase_t phase[SPLFM_MAX_UNISON], mod_phase, sub_phase;
    splfm_real noise_lp;                 /* the noise's low-pass */
    splfm_real f[4], fs[4];              /* its filter's states (two SVF stages), the mid's and the side's */
    uint32_t nrng;                       /* its random numbers */
    splfm_real menv;                     /* its MOD ENV */
    int32_t mstage;                      /* 1 attack, 2 decay/sustain (released with the note) */
    splfm_phase_t l2_phase;              /* its LFO 2 (RETRIG: from its note-on) */
    splfm_real l2_sh;                    /* (its S&H value) */
    splfm_real gsemi;                    /* its glide: semitones still to go (0: on its note) */
} splfm_voice_t;

/* Read-only display snapshot. The phase guide is deliberately slowed 256:1 from the
 * rendered carrier frequency; carrier_phase is the actual (fast) carrier phase.
 * The wavetable frame display represents the oscillator pre-filter/FX. */
typedef struct {
    uint32_t on, last, table;
    float lfo1, lfo2, lfo1_rate, lfo2_rate, lfo1_value, lfo2_value;
    struct {
        uint32_t age;
        int32_t stage, mstage, warp, mip;
        float wt, index, env, menv, l2, l2_value, freq, wk, fb, guide, carrier_phase;
    } voice[SPLFM_MAX_VOICES];
} splfm_viz_t;

typedef struct {
    float sr;
    const splfm_wt_t *wt;                /* SPLFM_WT_LEN elements, filled by splfm_tables() */
    /* parameters: as set, and the smoothed copies of the continuous ones */
    float p[SPLFM_NPARAM];
    splfm_real s_wt, s_fine, s_level, s_fm, s_fb, s_openv, s_lfoamt, s_cutoff, s_res;
    /* the voices (MONO plays v[0], as the website's one voice) */
    splfm_voice_t v[SPLFM_MAX_VOICES];
    int32_t held[SPLFM_MAX_HELD];        /* the keys down, oldest first */
    uint32_t nheld;
    int32_t note;                        /* the latest note started (the screen's) */
    uint32_t last;                       /* its voice */
    uint32_t clock;                      /* counts note starts: the voices' ages */
    float bend;
    splfm_phase_t lfo_phase;             /* in cycles */
    splfm_real sh;                       /* the S&H value */
    splfm_phase_t l2_phase;              /* LFO 2 when FREE (one for all), and its S&H value and random numbers */
    splfm_real l2_sh;
    uint32_t l2rng;
    int32_t gl_have;                     /* a note has played (glide has a pitch to start from) */
    uint32_t rng, urng;                  /* the S&H's random numbers; the unison copies' start phases' */
    uint32_t uni_cap;                    /* the most unison copies a note in POLY (the CPU's budget: 4 notes x this) */
    volatile int32_t table_built, table_need;   /* the table in the memory; the one to build (-1 none) */
    float tfade;                         /* the voices' level through a table change (1 = up) */
    splfm_wt_t sine[SPLFM_WT_SIZE + 1u]; /* a sine of its own (the sub's: the bank's tables do not start on one) */
    float side[SPLFM_BLOCK];             /* this block's side signal (the unison's stereo spread), for splfm_fx */
    splfm_real scr_pm[SPLFM_BLOCK], scr_env[SPLFM_BLOCK];   /* a voice's span: its phase modulation and envelope a sample */
    uint32_t side_pos, side_on;
    /* the fx: drive, ping-pong delay, output */
    float drive_k, drive_norm;           /* tanh(k x) / tanh(k), k = 1 + 24 drive */
    float drive_lut[SPLFM_DRIVE_N + 1u]; /* that curve over [-1, 1], as the browser's WaveShaper has it: rebuilt when
                                          * DRIVE changes, read with linear interpolation (2 tanh a sample saved) */
    float g_drive, g_dry, g_wet, g_fb, d_time;   /* smoothed (the browser's setTargetAtTime) */
    float up_z[32], dn_z[48];            /* the 2x oversampler's histories: the input's and the even outputs', each
                                          * written twice (16 apart) so the filters read them without wrapping; the
                                          * odd outputs' (a ring of 16) */
    uint32_t up_i, dn_i;
    int16_t *dl, *dr;
    uint32_t dlen, dpos;
    float out_gain;
    /* chorus, reverb, OTT */
    float ch_buf[SPLFM_CHORUS_LEN], g_ch, ch_ph;
    uint32_t ch_pos;
    int16_t *rv;                         /* the reverb's lines (NULL: none) */
    uint32_t rv_len, rv_off[12], rv_n[12], rv_pos[12], rv_half, rv_on, rv_tp[14];   /* (rv_tp: the output taps) */
    float g_rv, rv_in, rv_ol, rv_or, rv_pl, rv_pr, rv_lp1, rv_lp2, rv_t1, rv_t2, rv_mph, rv_sc;
    float g_ott, ott_lp[2][2], ott_env[3], ott_g[3];
    uint32_t ott_n;
    /* the device's safety limiter (splfm_limit) */
    float lim_g;
    /* the player: the keys held, and the arp on its clock (splfm_key, splfm_arp, splfm_play) */
    struct {
        int32_t phys[SPLFM_MAX_HELD];    /* keys down, as pressed, and their velocities */
        float phys_v[SPLFM_MAX_HELD];
        uint32_t nphys;
        int32_t held[SPLFM_MAX_HELD];    /* the arp's notes (LATCH: the chord last played) */
        float held_v[SPLFM_MAX_HELD];
        uint32_t nheld;
        int32_t arp;                     /* 0 off, 1 on, 2 latch */
        int32_t running, cur, k;         /* the clock runs; the arp's note sounding (-1); the next tick in its 8th */
        uint32_t tick, count, rng;
        float pos, off_in;               /* samples into this 8th; until the arp's note ends (<0: none) */
        int32_t ext;                     /* the clock follows ticks from outside (splfm_ext_tick), not the tempo */
        uint32_t nq;                     /* ext: the ticks to come, in samples from now (each with its swing) */
        float q[8], ext_len;             /* ext: the ticks' length, as measured (samples) */
    } pl;
    /* the step sequencer, on the same clock (splfm_seq_*) */
    struct {
        int8_t note[SPLFM_STEPS];        /* each step's note, -1 a rest */
        uint16_t acc;                    /* the accented steps (bit i: step i) */
        uint32_t len;                    /* 1..SPLFM_STEPS */
        int32_t on, step, cur;           /* playing; the next step; its note sounding (-1) */
        int32_t shown;                   /* the step played last (-1: none yet): the FM-1's playhead */
        float off_in;                    /* until that note ends (<0: none) */
    } sq;
    /* the screens' view of the voices (the FM-1's pages, the Lab's worklet), written once a span by
     * splfm_voice_render and only read elsewhere: it changes nothing that is heard. Bit k of on: voice k sounds; its
     * WT POS as it plays (0..1, after the LFO and the matrix) and its FM index as it plays (after OP ENV and the
     * matrix). Its envelopes are the voice's own (env, stage, menv, mstage) */
    struct {
        uint32_t on;
        float wt[SPLFM_MAX_VOICES], index[SPLFM_MAX_VOICES];
        float wk[SPLFM_MAX_VOICES], fb[SPLFM_MAX_VOICES], guide[SPLFM_MAX_VOICES];
        uint32_t age[SPLFM_MAX_VOICES];
        int32_t warp[SPLFM_MAX_VOICES], mip[SPLFM_MAX_VOICES];
    } viz;
} splfm_t;

/* fill the wavetables (once, at boot: about 1 M multiply-adds). scratch: SPLFM_TABLES_SCRATCH floats of working
 * room, for the call only (the FM-1 lends it the delay lines, before splfm_init) */
#define SPLFM_TABLES_SCRATCH (2u * SPLFM_WT_SIZE)
void splfm_tables(splfm_wt_t *wt, float *scratch);     /* table 0 */

/* the bank: SPLFM_NTABLES tables, one built at a time (the memory holds one). Changing SPLFM_TABLE fades the voices
 * out (5 ms); then splfm_table_wanted says which table to build, the host builds it with splfm_table_build (outside
 * the audio interrupt on the FM-1: ~1 M multiply-adds, while the voices are silent) and says so with
 * splfm_table_done, and the voices fade back in (10 ms) */
#define SPLFM_NTABLES 16u
extern const char *const SPLFM_TABLE_NAMES[SPLFM_NTABLES];
void splfm_table_build(splfm_wt_t *wt, float *scratch, uint32_t id);
int32_t splfm_table_wanted(const splfm_t *s);          /* the table to build, or -1 */
void splfm_table_done(splfm_t *s, uint32_t id);

/* reset to the Init patch. wt: the filled tables; dl, dr: SPLFM_DELAY_LEN(sr) int16 each (zeroed here) */
void splfm_init(splfm_t *s, float sr, const splfm_wt_t *wt, int16_t *dl, int16_t *dr);

/* lend the reverb its lines: SPLFM_REVERB_LEN(sr) int16 (zeroed here); call after splfm_init */
void splfm_reverb_mem(splfm_t *s, int16_t *buf, uint32_t len);
void splfm_set(splfm_t *s, uint32_t id, float v);        /* clamped to the parameter's range; non-finite: ignored */
void splfm_patch(splfm_t *s, const float v[SPLFM_NPARAM]);
void splfm_note_on(splfm_t *s, int32_t note, float vel); /* vel 0..1 */
void splfm_note_off(splfm_t *s, int32_t note);
void splfm_all_off(splfm_t *s);
void splfm_bend(splfm_t *s, float semitones);

/* the browser's two halves, for a host that splits blocks at timed events (the website's worklet):
 * once per SPLFM_BLOCK frames call splfm_voice_begin, then splfm_voice_render for each span of it (notes between
 * spans), then splfm_fx over the whole block */
void splfm_voice_begin(splfm_t *s);
void splfm_voice_render(splfm_t *s, float *mono, uint32_t n);
void splfm_fx(splfm_t *s, const float *mono, float *l, float *r, uint32_t n);

/* the player, between the keys (and MIDI) and the voices: with the arp off a key plays its note; on, the keys held
 * (or, LATCH, the chord last played) are played in turn on the clock (SPLFM_BPM, SPLFM_SWING; the Lab's 24 ticks a
 * beat). splfm_play renders the voices' block in spans between the clock's events (as the browser's worklet) */
void splfm_key(splfm_t *s, int32_t note, float vel, int down);
void splfm_arp(splfm_t *s, int32_t state);              /* 0 off, 1 on, 2 latch */
void splfm_play(splfm_t *s, float *mono, uint32_t n);   /* splfm_voice_begin + splfm_voice_render, with the clock */
extern const char *const SPLFM_ARP_MODE_NAMES[4];
extern const char *const SPLFM_ARP_RATE_NAMES[6];

/* the sequencer (the Lab's: a 16th a step, the gate 0.8 of a step, an accent at full velocity, else 0.72). It plays
 * from step 0 when started, on the clock the arp uses (if the arp is running it keeps time with it) */
void splfm_seq_step(splfm_t *s, uint32_t step, int32_t note, int acc);   /* note -1: a rest */
void splfm_seq_len(splfm_t *s, uint32_t len);
void splfm_seq_run(splfm_t *s, int on);
/* an outside clock (MIDI clock, 24 a beat): splfm_ext(1), then each tick as it falls, `at` samples into the next
 * block and `len` the length of a tick as measured. The arp and the sequencer step on those ticks (with the swing);
 * nothing comes, nothing steps. splfm_ext(0): the tempo's clock again, on from the tick it had reached */
void splfm_ext(splfm_t *s, int on);
void splfm_ext_tick(splfm_t *s, float at, float len);
/* a note in the scale (SPLFM_SCALE, SPLFM_ROOT): the nearest at or below it; CHROM: the note itself */
int32_t splfm_snap(const splfm_t *s, int32_t note);
extern const char *const SPLFM_SCALE_NAMES[6];
extern const char *const SPLFM_NOTE_NAMES[12];

/* the latest note's pitch in Hz (the FM-1's scope follows it), and the voices sounding */
float splfm_freq(const splfm_t *s);
void splfm_viz_read(const splfm_t *s, splfm_viz_t *out);
uint32_t splfm_active(const splfm_t *s);

/* all of it: n frames of stereo, in SPLFM_BLOCK pieces (n a multiple of SPLFM_BLOCK keeps the browser's control rate) */
void splfm_process(splfm_t *s, float *l, float *r, uint32_t n);

/* the FM-1's safety limiter: a peak limiter at ceiling (instant attack, 120 ms release), never above full scale */
void splfm_limit(splfm_t *s, float *l, float *r, uint32_t n, float ceiling);
