/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Charles Vestal
 * Copyright (C) 2026 SPLNTR (splntrAVdesigns) */
/* SPLFM on the FM-1, Phase F2a: the SPLFM Mini engine from splntr-microtools.com/lab (splfm-core, core/: the same
 * voice, fx and ten factory presets, ported 1:1 and tested against the browser's) played by the FM-1's keys and MIDI.
 * The screen still shows every control as it arrives, by the name the app knows it by (plat.h B_*, EN_*, the keys),
 * from fm1-base's template: OCT- / OCT+ set the keys' octave, PRESET picks one of the ten presets, MASTER the volume,
 * SAVE stores the settings; the keys play with velocity and pressure (lib/touch.h), shown on them. The device's
 * controls for the engine's parameters (the encoders, the pages) come in Phase F3.
 * Part of the unity build (device/unity.c, host/plat_host.c), after the platform: gfx.c and announce.c are in scope.
 * splfm-core is compiled apart, at -O2 (fm1.toml o2). */
#include "fastmath.h"
#include "splfm_core.h"

#define SET_MAGIC 0x35504C53u            /* "SLP5": the library's settings record (SLP4's, with set.preset 0..127 the
                                          * library's: bank * 16 + sound); SLP4, SLP3, SLP2 and TPL1 are read and kept,
                                          * their factory preset numbers mapped to the library's (LIB_OLD) */
#define SET_MAGIC4 0x34504C53u           /* "SLP4": F4's (the same fields: set.preset the old factory numbers) */
#define SET_MAGIC3 0x33504C53u           /* "SLP3": part 2's (36 bytes: up to the pattern) */
#define SET_MAGIC2 0x32504C53u           /* "SLP2": F4 part 1's (16 bytes: up to midi_ch) */
typedef struct {
    uint32_t magic;
    int8_t octave;                       /* -2 .. +2: the keys' (the preset has an octave of its own) */
    uint8_t preset;                      /* 0 .. NPRE-1 the library's (bank * 16 + sound), USER_BASE + u user slot u */
    uint8_t ble_off;                     /* Bluetooth switched off (REC held); 0, the default: on */
    uint8_t palette;                     /* the displays' colors: one of the Lab's five (ui.c PAL_NAME) */
    uint8_t bpm;                         /* the global settings, as the engine's parameters keep them (GLOBALS): */
    uint8_t swing;                       /*   BPM 40..240; swing 0..50 (%); arp mode 0..3, rate 0..5, octaves 1..4, */
    uint8_t arp_mode, arp_rate, arp_oct; /*   gate 5..100 (%); MIDI channel 0 (OMNI) .. 16 */
    uint8_t arp_gate, midi_ch;
    uint8_t scale, root;                 /*   scale 0..5 (5: CHROM, no lock), root 0..11 */
    uint8_t seq_len;                     /* the pattern: 1..16 steps, the accented ones, each step's note (-1: a rest) */
    uint16_t seq_acc;
    int8_t seq_note[SPLFM_STEPS];
    uint8_t sync;                        /* the clock: 0 INT, 1 OUT (sends MIDI clock), 2 IN (follows one; else its own) */
} settings_t;
static settings_t set;
static uint8_t set_dirty;                /* changed since the last save: SAVE is lit */

/* the engine's parameters that are global settings on the FM-1: a preset does not change them (they are put back
 * after each), turning one changes the settings (SAVE keeps them) */
#define NGLOB 10u
static const uint8_t GLOBALS[NGLOB] = {SPLFM_BPM, SPLFM_SWING, SPLFM_ARP_MODE, SPLFM_ARP_RATE, SPLFM_ARP_OCT,
                                       SPLFM_ARP_GATE, SPLFM_MIDI_CH, SPLFM_SCALE, SPLFM_ROOT,
                                       SPLFM_SYNC};
static int is_global(uint32_t id)
{
    uint32_t i;
    for (i = 0; i < NGLOB; i++)
        if (GLOBALS[i] == id)
            return 1;
    return 0;
}
static float global_get(uint32_t id)
{
    switch (id) {
    case SPLFM_BPM: return (float)set.bpm;
    case SPLFM_SWING: return (float)set.swing / 100.0f;
    case SPLFM_ARP_MODE: return (float)set.arp_mode;
    case SPLFM_ARP_RATE: return (float)set.arp_rate;
    case SPLFM_ARP_OCT: return (float)set.arp_oct;
    case SPLFM_ARP_GATE: return (float)set.arp_gate / 100.0f;
    case SPLFM_SCALE: return (float)set.scale;
    case SPLFM_ROOT: return (float)set.root;
    case SPLFM_SYNC: return (float)set.sync;
    default: return (float)set.midi_ch;
    }
}
static void global_put(uint32_t id, float v)
{
    uint8_t b = (uint8_t)(int32_t)(v * (id == SPLFM_SWING || id == SPLFM_ARP_GATE ? 100.0f : 1.0f) + 0.5f);
    switch (id) {
    case SPLFM_BPM: set.bpm = b; break;
    case SPLFM_SWING: set.swing = b; break;
    case SPLFM_ARP_MODE: set.arp_mode = b; break;
    case SPLFM_ARP_RATE: set.arp_rate = b; break;
    case SPLFM_ARP_OCT: set.arp_oct = b; break;
    case SPLFM_ARP_GATE: set.arp_gate = b; break;
    case SPLFM_SCALE: set.scale = b; break;
    case SPLFM_ROOT: set.root = b; break;
    case SPLFM_SYNC: set.sync = b; break;
    default: set.midi_ch = b; break;
    }
    set_dirty = 1;
}

static void upper(const char *s, char *d)   /* a preset's name, as the screen and the screen reader say it */
{
    while (*s) {
        *d++ = *s >= 'a' && *s <= 'z' ? (char)(*s - 32) : *s;
        s++;
    }
    *d = 0;
}
/* the controls by their names in plat.h, in its order */
static const char *const BTN_NAME[NB] = {"FX", "SEL", "ENV", "LFO", "EDIT", "GLO", "HOME", "SAVE", "ARP", "SEQ",
                                         "PLAY", "REC", "OCT-", "OCT+"};
static const char *const ENC_NAME[NE] = {"SELECT", "ALGO", "PRESET", "K1", "K2", "K3", "K4"};

/* ----------------------------------------------------------------- engine --- */
/* splfm-core, its wavetables (98 KB) and delay lines (88 KB) in the pool RAM; the tables are built once at boot,
 * in the delay lines' room before they are cleared (splfm_tables' scratch) */
#define SR 44100u
static splfm_wt_t wt[SPLFM_WT_LEN] PLAT_POOL;
static float tscratch[SPLFM_TABLES_SCRATCH] PLAT_POOL;   /* a table's build after boot (the delay lines are in use) */
static union {
    float scratch[SPLFM_TABLES_SCRATCH];
    int16_t d[2][SPLFM_DELAY_LEN(SR)];
} dly PLAT_POOL;
static int16_t rvb[SPLFM_REVERB_LEN(SR)] PLAT_POOL;   /* the reverb's lines (34 KB) */
/* the factory presets: the library (library_data.h, from app/library), 8 banks of 16: set.preset 0..127 is bank
 * set.preset / 16 (B1..B8), sound set.preset % 16. Each sound: the core's defaults and its own values */
#include "library_data.h"
#define NPRE LIB_N
static void lib_decode(uint32_t i, float *v)
{
    const lib_sound_t *s = &LIB[i < LIB_N ? i : 0u];
    uint32_t k;
    for (k = 0; k < SPLFM_NPARAM; k++)
        v[k] = SPLFM_PARAMS[k].def;
    for (k = 0; k < s->n; k++)
        v[LIB_ID[s->at + k]] = LIB_V[s->at + k];
}
/* the user slots (bank.c): set.preset USER_BASE + u is user slot u (0..127: bank u / 16, slot u % 16) */
#define PV2_NAME 16u                     /* a patch's name: 15 characters and its NUL ("": an empty slot) */
#define BANK_SLOTS 16u
#define NBANKS 8u
#define NUSER (BANK_SLOTS * NBANKS)
#define USER_BASE 128u
static char user_name[NUSER][PV2_NAME];  /* each slot's name ("": empty) */
/* the pattern block (SQB_LEN bytes; the same in SysEx and the Lab's links): [0] bit 0 present, bits 1-2 the arp
 * (0 off, 1 on, 2 latch); [1] the pattern's length 1..16; [2..3] its accents (bit i: step i), lo, hi; [4..19] each
 * step's note (-1: a rest); [20] BPM 40..240; [21] swing 0..50 (%); [22] arp mode (bits 0-1), rate (2-4), octaves - 1
 * (5-6); [23] arp gate 5..100 (%); [24] scale 0..5, [25] root 0..11: the key the pattern is in (not applied) */
#define SQB_LEN 26u
typedef struct {
    uint8_t b[SQB_LEN];
} sqb_t;
static sqb_t user_sq;                    /* the pattern block of the user patch last read (preset_select, SysEx) */
/* the sound in use (a library sound or a user patch), as values: the main loop decodes it into the next of four
 * buffers and then posts SEV_PRESET with that buffer's number, so the render never reads one being written */
static float user_v[4][SPLFM_NPARAM];
static uint32_t user_cur;
static int user_used(uint32_t u);
static int user_load(uint32_t u, float *v, sqb_t *sq);
static void banks_init(void);
static const char *preset_name(uint32_t i) { return i >= USER_BASE ? user_name[(i - USER_BASE) % NUSER] : LIB[i % LIB_N].name; }
static char edit_name[PV2_NAME];         /* the name of a sound the computer sent to play (SysEx PUT EDIT): "" none */
static const char *edit_name_now(void) { return edit_name[0] ? edit_name : preset_name(set.preset); }
static const float *preset_v(uint32_t i) { (void)i; return user_v[user_cur]; }   /* (the sound in use, decoded) */
static splfm_t syn;                      /* the audio interrupt's alone, but at boot */
static volatile uint32_t viz_seq, viz_pulse_id, viz_pulse_at;
static uint32_t viz_prior_on, viz_prior_age;
static splfm_viz_t viz_pulse;             /* one recent short onset, not an event queue */

/* the main loop's notes and preset changes reach the engine through a queue, played at the next block's start (MIDI
 * in arrives in the audio interrupt and goes straight to it). One writer, one reader: no lock */
#ifndef RING_PUBLISH
#define RING_PUBLISH() __asm__ volatile("" ::: "memory")
#endif
enum { SEV_ON, SEV_OFF, SEV_ALL, SEV_PRESET, SEV_PARAM, SEV_ARP, SEV_SEQ, SEV_STEP, SEV_LEN, SEV_PATCH };
#define NEV 64u
static volatile uint32_t ev_q[NEV], ev_w, ev_r;
static volatile float ev_v[NEV];         /* a parameter's value (SEV_PARAM) */
static void ev_post_v(uint32_t type, uint32_t a, uint32_t b, float v)
{
    uint32_t w = ev_w;
    if (w - ev_r >= NEV)                 /* full (the audio stopped?): dropped */
        return;
    ev_q[w % NEV] = type << 24 | (a & 0xFFFFu) << 8 | (b & 0xFFu);
    ev_v[w % NEV] = v;
    RING_PUBLISH();
    ev_w = w + 1u;
}
static void ev_post(uint32_t type, uint32_t a, uint32_t b) { ev_post_v(type, a, b, 0.0f); }
static void ev_post_param(uint32_t id, float v) { ev_post_v(SEV_PARAM, id, 0, v); }

static void note_on(int32_t note, uint32_t vel) { ev_post(SEV_ON, (uint32_t)note, vel); }
static void note_off(int32_t note) { ev_post(SEV_OFF, (uint32_t)note, 0); }

static volatile uint8_t muted;           /* app_panic: silence until the next start */
static volatile int32_t sounding = -1;   /* the note the engine plays (-1: none held), for the screen and the tests */
static float gain_now;                   /* glides to MASTER: no step at a block's edge */

static volatile uint32_t midi_last, midi_last_port, midi_count;   /* the last message in (shown), and how many */
static uint32_t ck_frames;               /* the frames rendered so far (render) */
static volatile uint32_t ck_at_frames, ck_at_fast;   /* the render's start: its frames, app_tick_fast's count then */
static volatile uint32_t ck_fast;        /* app_tick_fast's count (10 kHz) */
static uint32_t ck_r24;                  /* IN: the last render's start, on plat_ticks24 */
static uint32_t ck_last_i, ck_quiet;     /* IN: the last tick's frame (whole), frames since it; */
static float ck_last_f, ck_len;          /*     its fraction; a tick's length, smoothed (0: not yet) */
static int ck_ext;                       /* IN: following */
static volatile uint32_t midi_held[4];   /* the notes MIDI holds down (bit n: note n): they light their keys too */
static volatile uint32_t ck_transport;   /* IN: Start / Stop counted (the UI's PLAY follows) */
static volatile uint32_t ck_next_i;      /* OUT: the next tick's frame, whole and fraction */
static volatile float ck_next_f;
static volatile uint8_t ck_start, ck_stop;   /* OUT: Start owed before the next tick, Stop owed now */
static volatile uint32_t ck_ble;         /* OUT: messages owed to Bluetooth (bit 0..7 ticks, 8 Start, 9 Stop) */

static void clock_in_tick(uint32_t t24, uint32_t n);
static void clock_out_phase(void);
static void midi_in(uint32_t n)              /* audio interrupt: the packets that came in */
{
    uint32_t pkt;
    int port;
    while (plat_midi_in(&pkt, &port)) {
        uint32_t st = (pkt >> 8) & 0xFFu, d1 = (pkt >> 16) & 0x7Fu, d2 = pkt >> 24;
        if (st >= 0xF8u && st <= 0xFCu) {    /* the clock (IN: followed; else not) */
            if (set.sync == 2u) {
                if (st == 0xF8u)
                    clock_in_tick(plat_midi_in_t24(), n);
                else if (st == 0xFAu || st == 0xFBu || st == 0xFCu) {   /* Start, Continue (from the top), Stop */
                    splfm_seq_run(&syn, 0);
                    if (st != 0xFCu)
                        splfm_seq_run(&syn, 1);
                    ck_transport++;
                }
            }
            continue;
        }
        uint32_t ch = (uint32_t)(syn.p[SPLFM_MIDI_CH] + 0.5f);   /* (the MIDI channel: 0 OMNI) */
        if (st >= 0x80u && st < 0xF0u && ch && (st & 0x0Fu) != ch - 1u)   /* another channel's (not OMNI) */
            continue;
        if (st != 0xF8u && st != 0xFEu) {    /* (clock and active sensing would flood the screen) */
            midi_last = pkt;
            midi_last_port = (uint32_t)port;
            midi_count++;
        }
        if ((st & 0xF0u) == 0x90u && d2) {   /* (through the player: the arp plays MIDI's notes too) */
            splfm_key(&syn, (int32_t)d1, (float)d2 / 127.0f, 1);
            midi_held[d1 >> 5 & 3u] |= 1u << (d1 & 31u);
        } else if ((st & 0xF0u) == 0x80u || (st & 0xF0u) == 0x90u) {
            splfm_key(&syn, (int32_t)d1, 0, 0);
            midi_held[d1 >> 5 & 3u] &= ~(1u << (d1 & 31u));
        }
        else if ((st & 0xF0u) == 0xE0u)      /* pitch bend: +-2 semitones */
            splfm_bend(&syn, (float)((int32_t)(d1 | (d2 & 0x7Fu) << 7) - 8192) * (2.0f / 8192.0f));
        else if ((st & 0xF0u) == 0xB0u && (d1 == 120u || d1 == 123u)) {   /* all sound / all notes off */
            splfm_all_off(&syn);
            midi_held[0] = midi_held[1] = midi_held[2] = midi_held[3] = 0;
        }
    }
}

static void ev_drain(void)                   /* audio interrupt: the main loop's events, in order */
{
    uint32_t r = ev_r;
    while (r != ev_w) {
        uint32_t e = ev_q[r % NEV], a = (e >> 8) & 0xFFFFu, b = e & 0xFFu;
        switch (e >> 24) {
        case SEV_ON: splfm_key(&syn, (int32_t)a, (float)b / 127.0f, 1); break;
        case SEV_OFF: splfm_key(&syn, (int32_t)a, 0, 0); break;
        case SEV_ALL: splfm_all_off(&syn); break;
        case SEV_PRESET:
            if (a < NPRE || a >= USER_BASE) {   /* (its values: in buffer b) */
                uint32_t g;
                splfm_patch(&syn, user_v[b & 3u]);
                for (g = 0; g < NGLOB; g++)  /* (the global settings stay) */
                    splfm_set(&syn, GLOBALS[g], global_get(GLOBALS[g]));
            }
            break;
        case SEV_ARP: splfm_arp(&syn, (int32_t)a); break;
        case SEV_PATCH: {                /* a sound to play (SysEx PUT EDIT): user buffer b; the globals stay */
            uint32_t g;
            splfm_patch(&syn, user_v[b & 3u]);
            for (g = 0; g < NGLOB; g++)
                splfm_set(&syn, GLOBALS[g], global_get(GLOBALS[g]));
            break;
        }
        case SEV_SEQ:
            if (set.sync == 1u && !a != !syn.sq.on) {   /* OUT: Start before the first tick, or Stop */
                if (a)
                    clock_out_phase();
                else
                    ck_stop = 1;
            }
            splfm_seq_run(&syn, (int)a);
            break;
        case SEV_STEP: splfm_seq_step(&syn, a & 0xFFu, (int32_t)b - 1, (int)(a >> 8 & 1u)); break;   /* (b: note + 1) */
        case SEV_LEN: splfm_seq_len(&syn, a); break;
        case SEV_PARAM: splfm_set(&syn, a, ev_v[r % NEV]); break;
        }
        r++;
    }
    RING_PUBLISH();
    ev_r = r;
}

/* the render's cost by stage, for the CPU breakdown on the screen: running totals of plat_ticks24 ticks (voice, fx,
 * limiter) and of the frames rendered, written here, read by the UI as differences (no reset, no race) */
enum { DSP_VOICE, DSP_FX, DSP_LIMIT, DSP_N };
static volatile uint32_t dsp_ticks[DSP_N], dsp_frames;
static volatile uint32_t dsp_peak;        /* the heaviest 128-frame block since GLO's readout last looked, % of its time */

/* what plays, for the Play view's scope and bars: the mono sum after the limiter (before MASTER), the latest
 * SCOPE_N samples; written here, read by the UI */
#define SCOPE_N 4096u                   /* (two cycles of the lowest notes: 0.09 s) */
static int16_t scope_ring[SCOPE_N] PLAT_POOL;
static volatile uint32_t scope_w;

/* ---------------------------------------------------------- MIDI clock --- */
/* IN: each tick (F8) placed in the block at the time it came (plat_midi_in_t24: a block later than it came, the same
 * each tick, so no jitter of the block's); its length measured, smoothed; Start / Continue / Stop play and stop the
 * sequencer. No tick for 250 ms: the tempo's clock again. OUT: ticks at the tempo from app_tick_fast (10 kHz, on the
 * audio's frames: the render's frame count and the ticks since it), Start before the first when PLAY starts the
 * sequencer, Stop when it stops; to USB at once (plat_midi_rt), to Bluetooth from app_tick */
static void clock_in_tick(uint32_t t24, uint32_t n)   /* render: an F8 */
{
    float at = (float)(int32_t)(t24 - ck_r24) * (44100.0f / 24000000.0f), d;
    at = at < 0 ? 0 : at > (float)(n - 1u) ? (float)(n - 1u) : at;
    d = (float)(int32_t)(ck_frames - ck_last_i) + at - ck_last_f;   /* (frames since the last) */
    if (ck_ext && d > 4.0f)              /* (a tick's length, smoothed; the first after a pause: a new start) */
        ck_len = ck_len > 0 && d < 4.0f * ck_len && d > 0.25f * ck_len ? ck_len + (d - ck_len) * 0.15f : d;
    ck_last_i = ck_frames, ck_last_f = at;
    ck_quiet = 0;
    if (!ck_ext) {
        ck_ext = 1;
        splfm_ext(&syn, 1);
    }
    splfm_ext_tick(&syn, at, ck_len);
    if (ck_len > 0) {                    /* the tempo for the synced LFOs and delay (to a tenth) */
        float bpm = 44100.0f * 60.0f / (24.0f * ck_len);
        bpm = (float)(int32_t)(bpm * 10.0f + 0.5f) / 10.0f;
        if (bpm >= 40.0f && bpm <= 300.0f && (bpm - syn.p[SPLFM_BPM] > 0.15f || syn.p[SPLFM_BPM] - bpm > 0.15f))
            splfm_set(&syn, SPLFM_BPM, bpm > 240.0f ? 240.0f : bpm);
    }
}
static void clock_quiet(uint32_t n)       /* render: no tick for 250 ms, the tempo's clock again */
{
    if (!ck_ext)
        return;
    ck_quiet += n;
    if (ck_quiet >= 11025u) {
        ck_ext = 0;
        ck_len = 0;
        splfm_ext(&syn, 0);
        splfm_set(&syn, SPLFM_BPM, global_get(SPLFM_BPM));
    }
}
static void clock_out_phase(void)        /* render: OUT, the sequencer starting: the ticks from this block's first frame */
{
    uint32_t f = plat_lock();
    ck_next_i = ck_frames, ck_next_f = 0;
    ck_start = 1;
    plat_unlock(f);
}
void app_tick_fast(void)                 /* 10 kHz: OUT's ticks, on time */
{
    uint32_t fast = ++ck_fast;
    float d, len;
    if (set.sync != 1u) {
        ck_start = ck_stop = 0;
        return;
    }
    if (ck_stop) {
        ck_stop = 0;
        plat_midi_rt(0xFC0Fu);         /* (cable 0, CIN F: one byte) */
        ck_ble |= 1u << 9;
    }
    len = 44100.0f * 60.0f / (24.0f * syn.p[SPLFM_BPM]);
    d = (float)(int32_t)(ck_at_frames - ck_next_i) + (float)(fast - ck_at_fast) * 4.41f - ck_next_f;
    if (d < 0)
        return;
    if (d > 4.0f * len) {                /* (far behind: a stall, a tempo change: from now) */
        ck_next_i = ck_at_frames, ck_next_f = (float)(fast - ck_at_fast) * 4.41f;
    }
    if (ck_start) {
        ck_start = 0;
        plat_midi_rt(0xFA0Fu);
        ck_ble |= 1u << 8;
    }
    plat_midi_rt(0xF80Fu);
    if ((ck_ble & 0xFFu) < 0xFFu)
        ck_ble++;
    ck_next_f += len;
    while (ck_next_f >= 1.0f) {          /* (whole frames into the count: the fraction stays small) */
        uint32_t w = (uint32_t)ck_next_f;
        ck_next_i += w;
        ck_next_f -= (float)w;
    }
}
void app_tick(void)                      /* 1 kHz: OUT's messages to Bluetooth (its queue: not from the 10 kHz tick) */
{
    uint32_t b = ck_ble;
    if (!b || !FM1B_BLE)
        return;
    ck_ble = 0;
    if (b >> 8 & 1u)
        plat_midi_send(0xFA0Fu, TO_BLE);
    for (b &= 0x2FFu; b & 0xFFu; b--)
        plat_midi_send(0xF80Fu, TO_BLE);
    if (b >> 9 & 1u)
        plat_midi_send(0xFC0Fu, TO_BLE);
}

static uint32_t midi_out_ch(void) { return set.midi_ch ? set.midi_ch - 1u : 0u; }   /* (OMNI sends on 1) */

/* Linked to the Lab (a HELLO came, sysex.c), the arp's and the sequencer's notes go to USB too, as the keys' do, so
 * the Lab plays what the FM-1 plays: one player (the FM-1's), heard on both. Read from the engine after each block
 * of the render: a new arp note (its count moved), a sequencer note started or ended. An 8th of a block late at most
 * (the render's 2.9 ms blocks; out at the next 2 kHz poll). Room kept for the note-offs owed. The render */
static uint8_t sx_linked;                /* a HELLO has come: the FM-1 says CHANGED and PLAYING, sends its notes */
static int32_t go_arp = -1, go_seq = -1; /* the arp's and the sequencer's notes sent and not yet ended (-1: none) */
static uint32_t go_count;                /* the arp's count when its note was sent */
static void go_send(int32_t note, uint32_t vel)   /* vel 0: the note's off */
{
    uint32_t ch = midi_out_ch();
    if (vel && plat_midi_out_room(TO_USB) < 3u)
        return;
    plat_midi_send(vel ? 0x09u | (0x90u | ch) << 8 | (uint32_t)note << 16 | vel << 24 :
                         0x08u | (0x80u | ch) << 8 | (uint32_t)note << 16, TO_USB);
}
static void gen_out(void)
{
    int32_t a = syn.pl.cur, q = syn.sq.cur;
    if (!sx_linked) {                    /* (unlinked: what was sent, ended) */
        if (go_arp >= 0)
            go_send(go_arp, 0), go_arp = -1;
        if (go_seq >= 0)
            go_send(go_seq, 0), go_seq = -1;
        go_count = syn.pl.count;
        return;
    }
    if (syn.pl.count != go_count || a != go_arp) {
        if (go_arp >= 0 && (a != go_arp || syn.pl.count != go_count))
            go_send(go_arp, 0), go_arp = -1;
        if (a >= 0 && syn.pl.count != go_count)
            go_send(a, 100u), go_arp = a;
        go_count = syn.pl.count;
    }
    if (q != go_seq) {
        if (go_seq >= 0)
            go_send(go_seq, 0);
        if (q >= 0) {
            int32_t i = syn.sq.shown;
            go_send(q, i >= 0 && (syn.sq.acc >> i & 1u) ? 127u : 92u);
        }
        go_seq = q;
    }
}

void app_render(int32_t *lr, uint32_t n, uint32_t master_q12)
{
    float l[SPLFM_BLOCK], r[SPLFM_BLOCK];
    float gain = (float)master_q12 / 4096.0f * 8388607.0f;   /* MASTER, read once a block; full scale 24-bit */
    uint32_t i, k;
    {
        uint32_t f = plat_lock();        /* (app_tick_fast reads the pair: together) */
        ck_at_frames = ck_frames, ck_at_fast = ck_fast;
        plat_unlock(f);
    }
    ++viz_seq; RING_PUBLISH();           /* visual readers never take a lock or block this callback */
    ev_drain();
    midi_in(n);
    clock_quiet(n);
    ck_r24 = plat_ticks24();
    for (k = 0; k < n; k += SPLFM_BLOCK) {   /* the browser's control rate: 128 frames (APP_BLOCK is 256) */
        uint32_t m = n - k < SPLFM_BLOCK ? n - k : SPLFM_BLOCK;
        float mono[SPLFM_BLOCK];
        uint32_t t0 = plat_ticks24(), t1, t2, t3;
        splfm_play(&syn, mono, m);           /* (splfm_process, in its stages, each timed; the arp on its clock) */
        gen_out();                           /* (linked: its arp's and sequencer's notes to the Lab) */
        t1 = plat_ticks24();
        splfm_fx(&syn, mono, l, r, m);
        t2 = plat_ticks24();
        splfm_limit(&syn, l, r, m, 0.98f);   /* (the browser's bus has a limiter: this stands in for it) */
        t3 = plat_ticks24();
        dsp_ticks[DSP_VOICE] += t1 - t0;
        dsp_ticks[DSP_FX] += t2 - t1;
        dsp_ticks[DSP_LIMIT] += t3 - t2;
        dsp_frames += m;
        {                                    /* this block's share of its own time: m frames at 44.1 kHz are m x 544
                                              * ticks of 24 a us (32-bit sums: no 64-bit divide on the FM-1) */
            uint32_t dt = t3 - t0, pc = (dt < 40000000u ? dt * 100u : 0xFFFFFFFFu) / (m * 544u);
            if (pc > dsp_peak)
                dsp_peak = pc;
        }
        for (i = 0; i < m; i++) {
            float mono_out = (l[i] + r[i]) * 0.5f;
            scope_ring[(scope_w + i) & (SCOPE_N - 1u)] = (int16_t)(fm_clampf(mono_out, -1.0f, 1.0f) * 32767.0f);
            gain_now += (gain - gain_now) * 0.004f;   /* ~5 ms: turning MASTER does not click */
            lr[2u * (k + i)] = muted ? 0 : (int32_t)(l[i] * gain_now);
            lr[2u * (k + i) + 1u] = muted ? 0 : (int32_t)(r[i] * gain_now);
        }
        RING_PUBLISH();
        scope_w += m;
        if (syn.viz.on && ((syn.viz.on & ~viz_prior_on) || syn.v[syn.last % SPLFM_MAX_VOICES].age != viz_prior_age)) {
            splfm_viz_read(&syn, &viz_pulse);
            viz_pulse_at = scope_w;
            ++viz_pulse_id;
        }
        viz_prior_on = syn.viz.on;
        viz_prior_age = syn.v[syn.last % SPLFM_MAX_VOICES].age;
    }
    RING_PUBLISH(); ++viz_seq;
    ck_frames += n;
    sounding = syn.nheld ? syn.note : -1;
}

void app_panic(void)
{
    muted = 1;
    sounding = -1;
}

/* --------------------------------------------------------------- settings --- */
static void settings_seq_defaults(void)  /* the scale off; the Lab's starter groove (C minor, from C4) */
{
    static const int8_t DEMO[SPLFM_STEPS] = {60, -1, 63, 60, 67, -1, 63, 65, 60, -1, 68, 67, 72, -1, 67, 63};
    uint32_t i;
    set.scale = 5;
    set.root = 0;
    set.seq_len = SPLFM_STEPS;
    set.seq_acc = 0x9111u;               /* (steps 1, 5, 9, 13, 16) */
    set.sync = 2;                        /* IN: a DAW's clock followed when one comes */
    for (i = 0; i < SPLFM_STEPS; i++)
        set.seq_note[i] = DEMO[i];
}
static void settings_defaults(void)
{
    set.magic = SET_MAGIC;
    set.octave = 0;
    set.preset = 0;
    set.ble_off = 0;
    set.palette = 0;
    set.bpm = 120;
    set.swing = 0;
    set.arp_mode = 0;
    set.arp_rate = 3;                    /* 1/16 */
    set.arp_oct = 1;
    set.arp_gate = 80;
    set.midi_ch = 0;                     /* OMNI */
    settings_seq_defaults();
}

static void settings_load(void)          /* the saved settings, or the defaults when there are none or they are wrong */
{
    int got = plat_store_load(OBJ_SETTINGS, &set, sizeof set), renum = got > 0 && set.magic != SET_MAGIC;
    if (got == (int)sizeof set && set.magic == SET_MAGIC4) {   /* F4's: the same, its preset an old factory number */
        set.magic = SET_MAGIC;
    } else if (got == 8 && set.magic == 0x54504C31u) {   /* F3's record ("TPL1": 8 bytes): kept, the new settings their defaults */
        settings_t old = set;
        settings_defaults();
        set.octave = old.octave, set.preset = old.preset, set.ble_off = old.ble_off, set.palette = old.palette;
        got = (int)sizeof set;
    } else if (got == 16 && set.magic == SET_MAGIC2) {   /* part 1's: kept (its fields are the first 16 bytes) */
        settings_seq_defaults();
        set.magic = SET_MAGIC;
        got = (int)sizeof set;
    } else if (got == 36 && set.magic == SET_MAGIC3) {   /* part 2's: kept (its fields are the first 36 bytes) */
        set.sync = 2;
        set.magic = SET_MAGIC;
        got = (int)sizeof set;
    }
    if (got == (int)sizeof set) {        /* (a pattern out of range: the starter one) */
        uint32_t i, bad = set.seq_len < 1u || set.seq_len > SPLFM_STEPS;
        for (i = 0; i < SPLFM_STEPS; i++)
            bad |= set.seq_note[i] < -1;
        if (bad) {
            uint8_t sc = set.scale, rt = set.root;
            settings_seq_defaults();
            set.scale = sc, set.root = rt;
        }
    }
    if (got != (int)sizeof set || set.magic != SET_MAGIC
        || set.octave < -2 || set.octave > 2 || (set.preset >= NPRE && set.preset < USER_BASE) || set.ble_off > 1u
        || set.palette >= 5u || set.bpm < 40u || set.bpm > 240u || set.swing > 50u || set.arp_mode > 3u
        || set.arp_rate > 5u || set.arp_oct < 1u || set.arp_oct > 4u || set.arp_gate < 5u || set.arp_gate > 100u
        || set.midi_ch > 16u || set.scale > 5u || set.root > 11u || set.sync > 2u)
        settings_defaults(), renum = 0;
    if (renum && set.preset < USER_BASE)     /* a record from before the library: its factory preset, the library's */
        set.preset = set.preset < LIB_NOLD ? LIB_OLD[set.preset] : 0u;
    if (set.preset >= USER_BASE && !(user_used(set.preset - USER_BASE) &&   /* a user slot: kept if it holds one */
                                     user_load(set.preset - USER_BASE, user_v[user_cur], 0)))
        set.preset = 0;
    if (set.preset < USER_BASE)          /* a library sound: decoded (the render plays user_v[user_cur]) */
        lib_decode(set.preset, user_v[user_cur]);
}

void app_init(void)                      /* the engine, then the saved settings and their preset */
{
    splfm_tables(wt, dly.scratch);
    splfm_init(&syn, (float)SR, wt, dly.d[0], dly.d[1]);
    splfm_reverb_mem(&syn, rvb, SPLFM_REVERB_LEN(SR));
    banks_init();
    settings_load();
    splfm_patch(&syn, preset_v(set.preset));
    {
        uint32_t g;
        for (g = 0; g < NGLOB; g++)
            splfm_set(&syn, GLOBALS[g], global_get(GLOBALS[g]));
        for (g = 0; g < SPLFM_STEPS; g++)    /* the saved pattern (stopped) */
            splfm_seq_step(&syn, g, set.seq_note[g], (int)(set.seq_acc >> g & 1u));
        splfm_seq_len(&syn, set.seq_len);
    }
}

/* --------------------------------------------------------------------- UI --- */
static struct {
    char msg[2][24];                     /* a short message over the header */
    uint32_t msg_until;
    uint32_t keys, btn;                  /* held at the last input */
    uint8_t vel[NKEYS], prs[NKEYS];      /* each key's last velocity, and its pressure while held */
    int32_t last_key;                    /* the key pressed last: its numbers in the header */
    uint8_t looking;                     /* Bluetooth MIDI devices: REC pressed, the scan's list up (lib/btdev) */
    uint32_t rec_t;                      /* REC went down (0: not held, or its hold already acted) */
    int32_t turns[NE];                   /* detents since boot, per encoder */
    uint32_t turned_at[NE];              /* when each was last turned: it shows lit for a moment */
    uint8_t redraw;
    uint32_t arp;                        /* the arp: 0 off, 1 on, 2 latch (not saved: off at power-on) */
    uint8_t seq_play, seq_rec;           /* the sequencer plays (PLAY); step entry (REC on the SEQ page) */
    int8_t oct_before;                   /* the octave before OCT- or OCT+ went down (both together: a rest, unchanged) */
    int32_t knote[NKEYS];                /* the note each key sounds (the scale's) */
    uint32_t transport, lit;             /* MIDI Start / Stop seen (ck_transport); the keys lit */
    uint32_t save_t;                     /* SAVE down since (0: up): a press saves the settings, a hold a patch */
    uint8_t save_mode;                   /* the save screen: PRESET picks the slot */
    uint32_t save_slot;
    uint32_t lit_btn, mid_btn;           /* the buttons lit, and half-lit */
    uint32_t saved_at;                   /* a patch saved at (0: not blinking): SAVE blinks twice */
} ui;

static void text_cat(char *d, const char *s)
{
    while (*d)
        d++;
    while (*s)
        *d++ = *s++;
    *d = 0;
}

static void int_text(int32_t v, char *b)     /* signed, no padding */
{
    char t[12];
    int n = 0;
    uint32_t u = (uint32_t)(v < 0 ? -v : v);
    do
        t[n++] = (char)('0' + u % 10u);
    while ((u /= 10u) && n < 11);
    if (v < 0)
        *b++ = '-';
    while (n)
        *b++ = t[--n];
    *b = 0;
}

#include "bank.c"                        /* the user banks: 128 slots, splfm patch v2 */

void app_say(const char *a, const char *b)
{
    uint32_t i;
    char t[48];
    for (i = 0; i < 23u && a && a[i]; i++)
        ui.msg[0][i] = a[i];
    ui.msg[0][i] = 0;
    for (i = 0; i < 23u && b && b[i]; i++)
        ui.msg[1][i] = b[i];
    ui.msg[1][i] = 0;
    ui.msg_until = plat_ms() + 1300u;
    ui.redraw = 1;
    if (ann_on()) {                          /* and to a screen reader (announce.c, fm1-reader) */
        t[0] = 0;
        text_cat(t, ui.msg[0]);
        if (ui.msg[1][0]) {
            text_cat(t, " ");
            text_cat(t, ui.msg[1]);
        }
        ann_say(t, 0, ANN_NOW);
    }
}

static void octave_text(char *t)
{
    t[0] = set.octave < 0 ? '-' : '+';
    t[1] = (char)('0' + (set.octave < 0 ? -set.octave : set.octave));
    t[2] = 0;
}

/* a screen reader that has just started listening (or asks) hears the whole screen */
static void speak(void)
{
    char t[96], o[4], o2[24];
    if (ann_on() && ann_where()) {
        octave_text(o);
        t[0] = 0;
        text_cat(t, APP_NAME ". OCTAVE ");
        text_cat(t, o);
        text_cat(t, ". PRESET ");
        upper(edit_name_now(), o2);        /* (a sound the Lab sent: its name) */
        text_cat(t, o2);
        if (midi_count) {                    /* the last MIDI message in, as the screen shows it */
            static const char *const PORT[NPORTS] = {"USB", "BLE", "TRS"};
            static const char HEX[] = "0123456789ABCDEF";
            uint32_t m = midi_last, b;
            char h[10];
            for (b = 0; b < 3u; b++) {
                uint32_t v = (m >> (8u + 8u * b)) & 0xFFu;
                h[3 * b] = HEX[v >> 4];
                h[3 * b + 1] = HEX[v & 15u];
                h[3 * b + 2] = b < 2u ? ' ' : 0;
            }
            text_cat(t, ". MIDI IN ");
            text_cat(t, midi_last_port < NPORTS ? PORT[midi_last_port] : "");
            text_cat(t, " ");
            text_cat(t, h);
        }
        ann_say(t, 0, ANN_NOW);
    }
    ann_tick(plat_ms());
}

static void note_name(int32_t note, char *b)
{
    static const char *const N[] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
    char o[12];
    b[0] = 0;
    text_cat(b, N[note % 12]);
    int_text(note / 12 - 1, o);
    text_cat(b, o);
}

static void octave_step(int32_t d)
{
    int32_t o = clamp(set.octave + d, -2, 2);
    char t[4];
    if (o == set.octave)
        return;
    ev_post(SEV_ALL, 0, 0);                   /* a key held across the change would not find its note off */
    set.octave = (int8_t)o;
    set_dirty = 1;
    octave_text(t);
    app_say("OCTAVE", t);
}

int splfm_ble_off(void) { return set.ble_off; }

/* REC held a second: Bluetooth off or on (kept with the settings, so it stays so at the next power-on) */
static void ble_toggle(void)
{
    set.ble_off = (uint8_t)!set.ble_off;
    set_dirty = 1;
    plat_ble_enable(!set.ble_off);
    app_say("BLUETOOTH", set.ble_off ? "OFF" : "ON");
}

/* REC: a Bluetooth MIDI device (FM1B_BLE_CENTRAL, lib/btdev): look for devices, then connect to the one ALGORITHM
 * picks, then let it go */
static void ble_device_say(void)
{
    char name[21];
    if (btdev_found(btdev_pick(), name, 0))
        app_say("DEVICE", name);
    else
        app_say("BLE", "SCANNING");
}
static void ble_device_button(void)
{
    int ev;
    if (!btdev_busy() && !ui.looking) {
        ui.looking = 1;
        app_say("BLE", "SCANNING");
        return;
    }
    ev = btdev_save();
    ui.looking = 0;
    app_say(ev == BTDEV_CONNECTING ? btdev_word(ev) : "BLE", ev == BTDEV_CONNECTING ? btdev_name() : btdev_word(ev));
}

/* the breakdown: each stage's share of the time the frames rendered took to play, % (from the running totals) */
static uint8_t dsp_pct[DSP_N];
static void dsp_update(void)
{
    static uint32_t last_t[DSP_N], last_f;
    uint32_t f = dsp_frames, i, df = f - last_f;
    if (!df)
        return;
    for (i = 0; i < DSP_N; i++) {
        uint32_t t = dsp_ticks[i], dt = t - last_t[i];
        float pct = (float)dt / ((float)df * ((float)(PLAT_TICKS_PER_US * 1000000u) / (float)SR)) * 100.0f;
        dsp_pct[i] = (uint8_t)(pct > 99.0f ? 99.0f : pct + 0.5f);
        last_t[i] = t;
    }
    last_f = f;
}

#include "ui.c"

/* ------------------------------------------------------------ presets --- */
/* the banks: 0..7 the library's (B1..B8), 8..15 the user's (U1..U8); a preset's bank, and a bank's sounds */
#define NBANKS_ALL (LIB_BANKS + NBANKS)
static uint32_t bank_of(uint32_t p) { return p >= USER_BASE ? LIB_BANKS + (p - USER_BASE) / BANK_SLOTS : p / 16u; }
static uint32_t bank_sounds(uint32_t b, uint32_t *out)   /* its presets, in order (a user bank: the filled slots) */
{
    uint32_t n = 0, i;
    for (i = 0; i < 16u; i++)
        if (b < LIB_BANKS)
            out[n++] = b * 16u + i;
        else if (user_used((b - LIB_BANKS) * BANK_SLOTS + i))
            out[n++] = USER_BASE + (b - LIB_BANKS) * BANK_SLOTS + i;
    return n;
}
/* PRESET: the next / previous sound in the bank of the one in use, round (BANKS chooses the bank) */
static uint32_t preset_step(uint32_t from, int32_t e)
{
    uint32_t order[16], n = bank_sounds(bank_of(from), order), i, at = 0;
    if (!n)
        return from;
    for (i = 0; i < n; i++)
        if (order[i] == from)
            at = i;
    return order[(uint32_t)(((int32_t)at + e % (int32_t)n + (int32_t)n) % (int32_t)n)];
}
/* BANKS: the next / previous bank that has sounds (the user banks with none are passed over), from the one in use;
 * the bank's first sound plays */
static uint32_t bank_step(uint32_t from, int32_t e)
{
    uint32_t b = bank_of(from), order[16], k, d = e < 0 ? NBANKS_ALL - 1u : 1u, steps = (uint32_t)(e < 0 ? -e : e);
    while (steps--)
        for (k = 0; k < NBANKS_ALL; k++) {
            b = (b + d) % NBANKS_ALL;
            if (bank_sounds(b, order))
                break;
        }
    return bank_sounds(b, order) ? order[0] : from;
}
/* the pattern block (sqb_t): SAVE takes one while the pattern plays or the arp is on, so a SEQ/ARP sound keeps its
 * pattern, tempo and arp; loading one puts them back (the engine, the settings: SAVE lit, the pages). Its scale and
 * root are the key the pattern is in (the Lab lays it on its pads by them): the FM-1's own scale lock is kept. */
static void sq_capture(sqb_t *q)
{
    uint32_t i;
    for (i = 0; i < SQB_LEN; i++)
        q->b[i] = 0;
    if (!ui.seq_play && !ui.arp)
        return;
    q->b[0] = (uint8_t)(1u | (ui.arp % 3u) << 1);
    q->b[1] = set.seq_len;
    q->b[2] = (uint8_t)set.seq_acc, q->b[3] = (uint8_t)(set.seq_acc >> 8);
    for (i = 0; i < SPLFM_STEPS; i++)
        q->b[4 + i] = (uint8_t)set.seq_note[i];
    q->b[20] = set.bpm, q->b[21] = set.swing;
    q->b[22] = (uint8_t)((set.arp_mode & 3u) | (set.arp_rate & 7u) << 2 | ((set.arp_oct - 1u) & 3u) << 5);
    q->b[23] = set.arp_gate, q->b[24] = set.scale, q->b[25] = set.root;
}
static void sq_apply(const sqb_t *q)
{
    static const uint8_t G[6] = {SPLFM_BPM, SPLFM_SWING, SPLFM_ARP_MODE, SPLFM_ARP_RATE, SPLFM_ARP_OCT,
                                 SPLFM_ARP_GATE};
    uint32_t i, rate = q->b[22] >> 2 & 7u;
    if (!(q->b[0] & 1u))
        return;
    set.seq_len = (uint8_t)(q->b[1] < 1u ? 1u : q->b[1] > SPLFM_STEPS ? SPLFM_STEPS : q->b[1]);
    set.seq_acc = (uint16_t)(q->b[2] | q->b[3] << 8);
    for (i = 0; i < SPLFM_STEPS; i++)
        set.seq_note[i] = (int8_t)((int8_t)q->b[4 + i] < -1 ? -1 : (int8_t)q->b[4 + i]);
    set.bpm = (uint8_t)(q->b[20] < 40u ? 40u : q->b[20] > 240u ? 240u : q->b[20]);
    set.swing = (uint8_t)(q->b[21] > 50u ? 50u : q->b[21]);
    set.arp_mode = (uint8_t)(q->b[22] & 3u);
    set.arp_rate = (uint8_t)(rate > 5u ? 5u : rate);
    set.arp_oct = (uint8_t)((q->b[22] >> 5 & 3u) + 1u);
    set.arp_gate = (uint8_t)(q->b[23] < 5u ? 5u : q->b[23] > 100u ? 100u : q->b[23]);
    set_dirty = 1;
    for (i = 0; i < 6u; i++)
        ev_post_param(G[i], global_get(G[i])), pg.p[G[i]] = global_get(G[i]);
    for (i = 0; i < SPLFM_STEPS; i++)
        ev_post(SEV_STEP, i | (set.seq_acc >> i & 1u) << 8, (uint32_t)(set.seq_note[i] + 1));
    ev_post(SEV_LEN, set.seq_len, 0);
    ui.arp = (uint8_t)(q->b[0] >> 1 & 3u) % 3u;
    ev_post(SEV_ARP, ui.arp, 0);
    ui.redraw = 1;
}
static void preset_select(uint32_t i)    /* a preset (a user slot: read from the flash), to the engine and the pages */
{
    char name[24];
    uint32_t buf, next = (user_cur + 1u) & 3u;
    if (i >= USER_BASE) {
        if (!user_load(i - USER_BASE, user_v[next], &user_sq)) {
            app_say("PRESET", "EMPTY");
            return;
        }
    } else {                             /* a library sound: decoded, with its pattern block if it has one (bank 5) */
        uint32_t k;
        lib_decode(i, user_v[next]);
        for (k = 0; k < SQB_LEN; k++)
            user_sq.b[k] = LIB[i % LIB_N].seq >= 0 ? LIB_SEQ[LIB[i % LIB_N].seq][k] : 0u;
    }
    user_cur = buf = next;
    set.preset = (uint8_t)i;
    set_dirty = 1;
    edit_name[0] = 0;
    sq_apply(&user_sq);                  /* its pattern, tempo and arp, if it carries them */
    ev_post(SEV_PRESET, i, buf);
    upper(preset_name(i), name);
    patch_from_preset();
    app_say("PRESET", name);
}
static void save_say(void)               /* "SAVE TO U1-03" "EMPTY" / its patch's name */
{
    char t[24], n[24];
    t[0] = 0;
    text_cat(t, "SAVE TO ");
    user_tag(ui.save_slot, n);
    text_cat(t, n);
    if (user_used(ui.save_slot))
        upper(user_name[ui.save_slot], n);
    else
        n[0] = 0, text_cat(n, "EMPTY");
    app_say(t, n);
    ui.redraw = 1;
}
/* SAVE held: the save screen; PRESET picks a user slot, SAVE saves the patch as it is now there, anything else
 * leaves it */
static void save_begin(void)
{
    uint32_t u;
    if (set.preset >= USER_BASE)         /* a user patch: its own slot */
        u = set.preset - USER_BASE;
    else
        for (u = 0; u < NUSER - 1u && user_used(u); u++)   /* else the first empty one */
            ;
    ui.save_mode = 1;
    ui.save_slot = u;
    save_say();
}
static void save_commit(void)
{
    char name[PV2_NAME], t[24];
    float v[SPLFM_NPARAM];
    uint32_t i, u = ui.save_slot;
    for (i = 0; i < SPLFM_NPARAM; i++)   /* the patch as the pages have it (the global settings: theirs, not saved) */
        v[i] = is_global(i) ? SPLFM_PARAMS[i].def : pg.p[i];
    user_name_for(edit_name_now(), u, name);
    ui.save_mode = 0;
    sq_capture(&user_sq);                /* (playing a pattern or arping: the sound keeps them) */
    if (user_save(u, name, v, &user_sq) != 0) {
        app_say("SAVE", "FAILED");
        return;
    }
    {                                    /* that slot is now the preset in use */
        uint32_t next = (user_cur + 1u) & 3u;
        for (i = 0; i < SPLFM_NPARAM; i++)
            user_v[next][i] = v[i];
        user_cur = next;
    }
    set.preset = (uint8_t)(USER_BASE + u);
    set_dirty = 1;
    edit_name[0] = 0;
    t[0] = 0;
    text_cat(t, "SAVED ");
    {
        char g[8];
        user_tag(u, g);
        text_cat(t, g);
    }
    upper(name, name);
    app_say(t, name);
    ui.saved_at = plat_ms() | 1u;        /* SAVE blinks twice (page_lights) */
    ui.redraw = 1;
}

#include "sysex.c"                       /* SysEx: the Lab and librarians, the sound playing and the user slots */

static uint32_t key_lit(int32_t note)       /* the key a note sounds on, at this octave (none: 0) */
{
    int32_t k = note - 53 - 12 * set.octave;
    return note >= 0 && k >= 0 && k < NKEYS ? 1u << k : 0u;
}
/* the button for the page on screen, lit: HOME the Play view, each page its button (PAGE_BTN: EDIT OSC, SEL FM, ENV, LFO,
 * FX, GLO, SEQ), a second or third page its first page's (FILTER and SPACE FX, MOD ENV ENV, LFO 2 and the MATRIX LFO,
 * VOICE and SUB EDIT, ARP and BANKS GLO). SAVE lights while held and on the save screen (the page button then dark: the
 * save screen is on the display), and blinks twice once a patch is saved */
static uint32_t page_lights(void)
{
    uint32_t pgi = page_parent(pg.page), b;
    if (pgi == PG_ARP || pgi == PG_BANKS)
        pgi = PG_GLOBAL;
    if (ui.saved_at) {                       /* saved: off, on, off, on (150 ms each), then the page's button */
        int32_t t = (int32_t)(plat_ms() - ui.saved_at);   /* (signed: saved_at is plat_ms() | 1, as save_t) */
        if (t < 0)
            t = 0;
        if (t >= 600)
            ui.saved_at = 0;
        else
            return (PAGE_BTN[pgi] < NB ? 1u << PAGE_BTN[pgi] : 0u) | ((uint32_t)t / 150u & 1u) << B_SAVE;
    }
    if (ui.save_mode)
        return 1u << B_SAVE;
    b = PAGE_BTN[pgi];
    return b < NB ? 1u << b : 0u;
}
static void input(void)
{
    uint32_t keys, btn = plat_buttons(), k;
    int32_t e;
    touch_poll();                            /* the sensed keys' presses, velocities and pressure */
    keys = touch_keys();
    for (k = 0; k < NKEYS; k++) {            /* key 0 is F3 (MIDI 53) */
        uint32_t bit = 1u << k, v;
        int32_t note = ui.knote[k];
        if ((keys & bit) && !(ui.keys & bit)) {
            note = ui.knote[k] = splfm_snap(&syn, 53 + (int32_t)k + 12 * set.octave);   /* (the scale's: kept to the release) */
            v = touch_vel(k);
            if (ui.seq_rec)                  /* step entry: the step, then the next (it sounds too) */
                seq_enter(note, v);
            ui.vel[k] = (uint8_t)v;
            ui.prs[k] = 0;
            ui.last_key = (int32_t)k;
            note_on(note, v);
            if (!(sx_linked && ui.arp))        /* linked, the arp on: its notes go instead (gen_out) */
                plat_midi_send(0x09u | (0x90u | midi_out_ch()) << 8 | (uint32_t)note << 16 | v << 24, TO_USB | TO_BLE);   /* BLE: if built with it */
        } else if (!(keys & bit) && (ui.keys & bit)) {
            ui.prs[k] = 0;
            note_off(note);
            plat_midi_send(0x08u | (0x80u | midi_out_ch()) << 8 | (uint32_t)note << 16, TO_USB | TO_BLE);
        } else if ((keys & bit) && touch_pressure(k) != ui.prs[k]) {   /* pressure: poly aftertouch */
            ui.prs[k] = touch_pressure(k);
            ui.redraw = 1;
            plat_midi_send(0x0Au | (0xA0u | midi_out_ch()) << 8 | (uint32_t)note << 16 | (uint32_t)ui.prs[k] << 24,
                           TO_USB | TO_BLE);
        }
    }
    for (k = 0; k < NB; k++) {               /* a button pressed: its name, and what it does here */
        uint32_t bit = 1u << k;
        if (!(btn & bit) || (ui.btn & bit))
            continue;
        if (pg.intro)                        /* a button ends the intro (and does what it does) */
            pg.intro = 0, ui.redraw = 1;
        if (ui.save_mode) {                  /* the save screen: SAVE saves, anything else leaves it */
            if (k == B_SAVE)
                save_commit();
            else {
                ui.save_mode = 0;
                app_say("SAVE", "CANCELLED");
            }
            continue;
        }
        if (k == B_OCTDN || k == B_OCTUP) {
            if (ui.seq_rec && (btn >> (k == B_OCTDN ? B_OCTUP : B_OCTDN) & 1u)) {   /* both: a rest (the octave kept) */
                octave_step(ui.oct_before - set.octave);
                seq_enter(-1, 0);
            } else {
                ui.oct_before = set.octave;
                octave_step(k == B_OCTDN ? -1 : 1);
            }
        } else if (k == B_SEL && ui.seq_rec)   /* step entry: SELECT a rest */
            seq_enter(-1, 0);
        else if (k == B_PLAY)
            seq_play_toggle();
        else if (k == B_REC && FM1B_BLE)
            ui.rec_t = plat_ms();                /* a press: on release (a hold switches Bluetooth) */
        else if (k == B_REC && (ui.seq_rec || pg.page == PG_SEQ))
            seq_rec_toggle();
        else if (k == B_ARP) {               /* the arp: OFF -> ON -> LATCH -> OFF */
            static const char *const AS[3] = {"OFF", "ON", "LATCH"};
            ui.arp = (ui.arp + 1u) % 3u;
            ev_post(SEV_ARP, ui.arp, 0);
            app_say("ARP", AS[ui.arp]);
            ui.redraw = 1;
        } else if (ui_button(k)) {             /* a page, the Play view, GLO */
        } else if (k == B_SAVE) {
            ui.save_t = plat_ms() | 1u;          /* on release (a hold: the save screen) */
        } else {
            app_say("BUTTON", BTN_NAME[k]);
        }
    }
    if (ui.save_t) {                         /* SAVE: held 0.6 s, the save screen; a press, the settings */
        if (btn >> B_SAVE & 1u) {
            if ((int32_t)(plat_ms() - ui.save_t) >= 600) {   /* (signed: save_t is plat_ms() | 1, a ms ahead on an even one) */
                ui.save_t = 0;
                save_begin();
            }
        } else {
            ui.save_t = 0;
            if (plat_store_save(OBJ_SETTINGS, &set, sizeof set) == 0) {
                set_dirty = 0;
                app_say("SAVED", "");
            } else {
                app_say("SAVE", "FAILED");
            }
        }
    }
    if (FM1B_BLE && ui.rec_t) {             /* REC: held a second, Bluetooth on / off; a press, a device */
        if (btn >> B_REC & 1u) {
            if (plat_ms() - ui.rec_t >= 1000u) {
                ui.rec_t = 0;
                ble_toggle();
            }
        } else {
            ui.rec_t = 0;
            if (ui.seq_rec || pg.page == PG_SEQ)   /* SEQ: step entry on / off */
                seq_rec_toggle();
            else if (FM1B_BLE_CENTRAL && !set.ble_off)
                ble_device_button();
            else
                app_say("BUTTON", "REC");
        }
    }
    for (k = 0; k < NE; k++) {               /* an encoder turned: its count; PRESET the preset */
        char t[12];
        if ((e = plat_enc((int)k)) == 0)
            continue;
        if (pg.intro)                        /* so does a knob */
            pg.intro = 0;
        ui.turns[k] += e;
        ui.turned_at[k] = plat_ms();
        ui.redraw = 1;
        if (k == EN_ALGO && FM1B_BLE_CENTRAL && ui.looking) {
            btdev_choose(btdev_pick() + e);
            ble_device_say();
        } else if (k == EN_PRESET && ui.save_mode) {   /* the save screen: the slot, all 128 */
            ui.save_slot = (uint32_t)(((int32_t)ui.save_slot + e % (int32_t)NUSER + (int32_t)NUSER) % (int32_t)NUSER);
            save_say();
        } else if (k == EN_PRESET && pg.page == PG_BANKS) {   /* BANKS: the bank (its first sound plays) */
            preset_select(bank_step(set.preset, e));
        } else if (k == EN_PRESET) {         /* the next / previous sound in the bank, round */
            preset_select(preset_step(set.preset, e));
        } else if (!ui_encoder(k, e)) {
            int_text(ui.turns[k], t);
            app_say(ENC_NAME[k], t);
        }
    }
    if (ui.transport != ck_transport) {      /* a MIDI Start or Stop: PLAY as the engine has it */
        ui.transport = ck_transport;
        ui.seq_play = (uint8_t)(syn.sq.on != 0);
        app_say("MIDI", ui.seq_play ? "START" : "STOP");
        ui.redraw = 1;
    }
    if (keys != ui.keys || btn != ui.btn)
        ui.redraw = 1;
    ui.keys = keys;
    ui.btn = btn;
    ui.lit = keys | key_lit(syn.pl.cur) | key_lit(syn.sq.cur);   /* (the arp's and the sequencer's notes light their keys) */
    for (k = 0; k < NKEYS; k++) {            /* and MIDI's (the Lab's keys while linked, a DAW's): theirs */
        int32_t n = 53 + (int32_t)k + 12 * set.octave;
        if (n >= 0 && n < 128 && (midi_held[n >> 5] >> (n & 31) & 1u))
            ui.lit |= 1u << k;
    }
    /* the buttons lit for what is on: the page's button (page_lights; SAVE while saving), ARP on (LATCH half-lit),
     * PLAY while the pattern plays (red during step entry), REC during step entry; a button held */
    ui.lit_btn = (ui.saved_at ? btn & ~(1u << B_SAVE) : btn) | page_lights() | (ui.arp == 1u ? 1u << B_ARP : 0u) |
                 (ui.seq_play ? 1u << B_PLAY : 0u) | (ui.seq_rec ? 1u << B_REC : 0u);
    ui.mid_btn = ui.arp == 2u ? 1u << B_ARP : 0u;
    plat_glow(1);                            /* the unlit buttons glow, readable in the dark */
    plat_play_red(ui.seq_rec);
    plat_leds(ui.lit_btn, ui.lit);
    plat_lights_mid(ui.mid_btn, 0);
}

void app_input_only(void) { input(); }

void app_ui_init(void)
{
    touch_on(1);                             /* velocity and pressure: the keys' readings on */
    ui_init();
    draw_intro(0);                           /* (the intro's first frame: the boot screen's, app_splash) */
    ui.redraw = 1;
}

void app_splash(void) { draw_intro(0); }   /* the boot screen: SPLNTR black, not the platform's paper */

void app_frame(void)
{
    static uint32_t last_pct, lit_until, last_ble, last_midi, last_cpu, cpu_at;
    static int32_t last_note = -2;
    uint32_t i, now = plat_ms(), pct = plat_master() * 100u / 4096u;
    {                                        /* a table to build: the engine has faded its voices out for it */
        int32_t t = splfm_table_wanted(&syn);
        if (t >= 0) {
            splfm_table_build(wt, tscratch, (uint32_t)t);
            splfm_table_done(&syn, (uint32_t)t);
            ui.redraw = 1;
        }
    }
    input();
    speak();
    sx_poll(now);                            /* (SysEx: CHANGED for the Lab, when it follows) */
    for (i = 0; i < NE; i++)                 /* an encoder's light goes out */
        if (ui.turned_at[i] && now - ui.turned_at[i] < 400u && now > lit_until)
            lit_until = ui.turned_at[i] + 300u;
    if (lit_until && now >= lit_until) {
        lit_until = 0;
        ui.redraw = 1;
    }
    if (FM1B_BLE_CENTRAL) {                  /* looking: a device found is named at once (REC connects to it) */
        static int found;
        int n = ui.looking ? btdev_count() : 0, ev;
        btdev_page(ui.looking && !set.ble_off);
        if (n > found && btdev_pick() < n)
            ble_device_say();
        found = n;
        while ((ev = btdev_event()) != BTDEV_NONE)   /* a device connected, given up or lost */
            if (ev == BTDEV_CONNECTED || ev == BTDEV_NO_ANSWER || ev == BTDEV_LOST)
                app_say("DEVICE", btdev_word(ev));
    }
    if (midi_count != last_midi || sounding != last_note) {   /* (MIDI in plays notes the keys did not) */
        last_midi = midi_count;
        last_note = sounding;
        ui.redraw = 1;
    }
    if (now - cpu_at >= 500u) {              /* the CPU readout and its breakdown, twice a second */
        uint8_t was[DSP_N];
        uint32_t i2;
        cpu_at = now;
        for (i2 = 0; i2 < DSP_N; i2++)
            was[i2] = dsp_pct[i2];
        dsp_update();
        if (plat_cpu_pct() != last_cpu || was[0] != dsp_pct[0] || was[1] != dsp_pct[1] || was[2] != dsp_pct[2] || pg.detail)
            ui.redraw = 1;
        last_cpu = plat_cpu_pct();
    }
    if (pct != last_pct || (uint32_t)(plat_ble_connected() | plat_ble_device() << 1) != last_ble ||
        (ui.msg_until && now >= ui.msg_until)) {
        last_pct = pct;
        last_ble = (uint32_t)(plat_ble_connected() | plat_ble_device() << 1);
        if (now >= ui.msg_until)
            ui.msg_until = 0;
        ui.redraw = 1;
    }
    if (pg.flash_id >= 0 && pg.flash_until && now >= pg.flash_until) {   /* a turned knob's light goes out */
        pg.flash_until = 0;
        ui.redraw = 1;
    }
    if (pg.intro) {                          /* the intro: its own frames, about 30 a second, until it ends */
        if (now - pg.intro_t0 < INTRO_MS) {
            if (now - pg.live_at >= 33u) {
                pg.live_at = now;
                draw_intro(now - pg.intro_t0);
            }
            ui.redraw = 0;
            return;
        }
        pg.intro = 0;
        ui.redraw = 1;
    }
    if (ui.redraw) {
        ui.redraw = 0;
        pg.live_at = now;
        ui_draw(0);
    } else if (now - pg.live_at >= 33u && ui_live()) {   /* the scope, the LFO: about 30 frames a second */
        pg.live_at = now;
        ui_draw(1);
    }
}

void app_redraw(void) { ui.redraw = 1; }   /* the screen mirror lost a part (fm1.toml mirror): all of it at the next frame */

/* ------------------------------------------------------------ companion --- */
/* the computer's side (fm1.toml companion = true: docs/COMPANION.md): the saved settings are a file a page can
 * download and send back (app.h APP_FILE_OBJS); the platform checks a file whole before it saves it */
int app_file_busy(void) { return 0; }   /* (nothing plays on its own here: a file may come at any time) */
void app_file_changed(uint32_t obj)      /* the computer replaced the settings or a bank: use them */
{
    if (obj >= OBJ_BANK0 && obj < OBJ_BANK0 + NBANKS) {   /* a bank: its names (the patch in use plays on) */
        banks_init();
        ui.redraw = 1;
        return;
    }
    if (obj != OBJ_SETTINGS)
        return;
    settings_load();
    ev_post(SEV_PRESET, set.preset, user_cur);
    patch_from_preset();
    palette_build(set.palette);
    set_dirty = 0;
    ui.redraw = 1;
}

#ifdef PLAT_HOST
/* the simulator's own commands: bank_spb2 B, bank B (1..8) rewritten as part 1's firmware saved it ("SPB2": no
 * pattern blocks), for the test of an FM-1 updated with banks saved before part 3 */
int app_host_cmd(const char *cmd, const char *a, const char *b, const char *c, const char *d)
{
    static uint8_t o[PLAT_STORE_MAX];
    uint32_t bk, i, k, n = 0;
    (void)b, (void)c, (void)d;
    if (!strcmp(cmd, "settings_slp4")) {   /* settings_slp4 P: F4's record (SLP4) saved with factory preset P (the old
                                          * numbers), then read again as at boot: the library's number for it */
        set.magic = SET_MAGIC4;
        set.preset = (uint8_t)atoi(a);
        plat_store_save(OBJ_SETTINGS, &set, sizeof set);
        settings_load();
        return 1;
    }
    if (!strcmp(cmd, "core_preset")) {   /* core_preset N: the core's preset N (splfm_presets.c, the Lab's ten as F2 had
                                          * them) played as the sound in use: the UI tests' fixed starting point */
        uint32_t n = (uint32_t)atoi(a) % SPLFM_NPRESETS, next = (user_cur + 1u) & 3u, k;
        for (k = 0; k < SPLFM_NPARAM; k++)
            user_v[next][k] = SPLFM_PRESETS[n].v[k];
        user_cur = next;
        ev_post(SEV_PRESET, set.preset, next);
        patch_from_preset();
        ui.redraw = 1;
        return 1;
    }
    if (!strcmp(cmd, "select")) {        /* select P: preset P (0..127 the library's, 128 + u user slot u) */
        uint32_t p = (uint32_t)atoi(a);
        if (p < NPRE || (p >= USER_BASE && p < USER_BASE + NUSER))
            preset_select(p);
        return 1;
    }
    if (strcmp(cmd, "bank_spb2"))
        return 0;
    bk = (uint32_t)(a[0] - '1');
    if (bk >= NBANKS || bank_read(bk) <= 0)
        return 1;
    bank_unpack();
    for (k = 0; k < 4u; k++)
        o[n++] = (uint8_t)(BANK_MAGIC2 >> (8u * k));
    o[n++] = (uint8_t)SPLFM_NPARAM, o[n++] = (uint8_t)(SPLFM_NPARAM >> 8);
    o[n++] = (uint8_t)BANK_SLOTS, o[n++] = 0;
    for (i = 0; i < BANK_SLOTS; i++) {
        for (k = 0; k < PV2_NAME; k++)
            o[n++] = (uint8_t)bank_buf.s[i].name[k];
        for (k = 0; k < SPLFM_NPARAM; k++)
            o[n++] = (uint8_t)bank_buf.s[i].q[k], o[n++] = (uint8_t)(bank_buf.s[i].q[k] >> 8);
    }
    plat_store_save(OBJ_BANK0 + bk, o, n);
    return 1;
}
int app_expect(const char *what, int *got)
{
    if (!strcmp(what, "octave"))
        *got = set.octave;
    else if (!strcmp(what, "preset"))
        *got = set.preset;
    else if (!strcmp(what, "dsp_frames"))   /* frames the render has timed (the breakdown runs) */
        *got = dsp_frames > 0u;
    else if (!strcmp(what, "note"))      /* the note the engine plays, -1 none */
        *got = sounding;
    else if (!strcmp(what, "dirty"))
        *got = set_dirty;
    else if (!strcmp(what, "vel"))           /* the last key's velocity and pressure */
        *got = ui.vel[ui.last_key];
    else if (!strcmp(what, "prs"))
        *got = ui.prs[ui.last_key];
    else if (!strcmp(what, "page"))      /* ui.c PG_*: 0 the Play view, 1 OSC .. 5 FX, 6 VOICE */
        *got = pg.page;
    else if (!strcmp(what, "intro"))     /* the intro plays */
        *got = (int)pg.intro;
    else if (!strcmp(what, "palette"))
        *got = set.palette;
    else if (!strcmp(what, "view"))
        *got = pg.view;
    else if (!strncmp(what, "param", 5)) {   /* paramN: parameter N (SPLFM_*) x 1000, the screen's copy */
        float v = pg.p[atoi(what + 5) % SPLFM_NPARAM];
        *got = (int)(v * 1000.0f + (v < 0 ? -0.5f : 0.5f));
    } else if (!strcmp(what, "table"))   /* the table the engine has built */
        *got = (int)syn.table_built;
    else if (!strcmp(what, "arp"))      /* the arp: 0 off, 1 on, 2 latch (the engine's) */
        *got = (int)syn.pl.arp;
    else if (!strcmp(what, "arp_notes"))   /* the arp's chord: its notes */
        *got = (int)syn.pl.nheld;
    else if (!strcmp(what, "seq"))      /* the sequencer plays (the engine's) */
        *got = syn.sq.on;
    else if (!strcmp(what, "keys_lit"))   /* the keys lit (bit k: key k), held or sounding the arp's or the sequencer's */
        *got = (int)ui.lit;
    else if (!strcmp(what, "lit_arp") || !strcmp(what, "lit_play") || !strcmp(what, "lit_rec"))   /* a button lit */
        *got = (int)(ui.lit_btn >> (what[4] == 'a' ? B_ARP : what[4] == 'p' ? B_PLAY : B_REC) & 1u);
    else if (!strcmp(what, "lit_btns"))   /* the buttons lit (bit k: plat.h's B_*: FX 1, SEL 2, ENV 4, LFO 8, EDIT 16,
                                           * GLO 32, HOME 64, SAVE 128, ARP 256, SEQ 512) */
        *got = (int)ui.lit_btn;
    else if (!strcmp(what, "mid_arp"))  /* ARP half-lit */
        *got = (int)(ui.mid_btn >> B_ARP & 1u);
    else if (!strcmp(what, "save_mode"))  /* the save screen (SAVE held) */
        *got = ui.save_mode;
    else if (!strcmp(what, "save_slot"))  /* its slot, 1..128 */
        *got = (int)ui.save_slot + 1;
    else if (!strncmp(what, "user", 4) && what[4] >= '0' && what[4] <= '9')   /* userN: slot N (1..128) holds a patch */
        *got = user_used((uint32_t)(atoi(what + 4) + 127) % NUSER);
    else if (!strcmp(what, "clock_ext"))  /* following a MIDI clock */
        *got = ck_ext;
    else if (!strcmp(what, "bpm10"))     /* the engine's tempo, in tenths */
        *got = (int)(syn.p[SPLFM_BPM] * 10.0f + 0.5f);
    else if (!strcmp(what, "seq_rec"))  /* step entry */
        *got = ui.seq_rec;
    else if (!strcmp(what, "seq_cur"))  /* the step on the SEQ page's knobs (1..16) */
        *got = (int)pg.seq_cur + 1;
    else if (!strcmp(what, "seq_len"))  /* the pattern's length (the engine's) */
        *got = (int)syn.sq.len;
    else if (!strncmp(what, "seq_note", 8) && what[8] >= '0' && what[8] <= '9')   /* seq_noteN: step N's (1..16), -1 a rest */
        *got = syn.sq.note[(atoi(what + 8) + 15) % 16];
    else if (!strncmp(what, "seq_acc", 7) && what[7] >= '0' && what[7] <= '9')    /* seq_accN: step N accented */
        *got = (int)(syn.sq.acc >> ((atoi(what + 7) + 15) % 16) & 1u);
    else if (!strcmp(what, "voices"))   /* the engine's voices sounding (MONO 1, POLY up to 4, ECO 8) */
        *got = (int)splfm_active(&syn);
    else if (!strncmp(what, "engine", 6) && what[6] >= '0' && what[6] <= '9') {   /* engineN: the engine's parameter N x 1000 */
        float v = syn.p[atoi(what + 6) % SPLFM_NPARAM];
        *got = (int)(v * 1000.0f + (v < 0 ? -0.5f : 0.5f));
    } else if (!strcmp(what, "engine_drive"))   /* the engine's DRIVE x 1000: a turn reached it */
        *got = (int)(syn.p[SPLFM_DRIVE] * 1000.0f + 0.5f);
    else if (!strncmp(what, "turns", 5))    /* turnsN: encoder N's count (plat.h EN_*) */
        *got = ui.turns[atoi(what + 5) % NE];
    else
        return 0;
    return 1;
}
#endif
