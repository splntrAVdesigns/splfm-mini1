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

#define SET_MAGIC 0x54504C31u            /* "TPL1": the bring-up settings record (the template's; SPLFM's own patch/store format replaces it in F3) */
typedef struct {
    uint32_t magic;
    int8_t octave;                       /* -2 .. +2: the keys' (the preset has an octave of its own) */
    uint8_t preset;                      /* 0 .. SPLFM_NPRESETS-1 (F1's "wave" byte: the record's size is unchanged) */
    uint8_t ble_off;                     /* Bluetooth switched off (REC held); 0, the default: on */
    uint8_t rsv[1];
} settings_t;
static settings_t set;
static uint8_t set_dirty;                /* changed since the last save: SAVE is lit */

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
static union {
    float scratch[SPLFM_TABLES_SCRATCH];
    int16_t d[2][SPLFM_DELAY_LEN(SR)];
} dly PLAT_POOL;
static splfm_t syn;                      /* the audio interrupt's alone, but at boot */

/* the main loop's notes and preset changes reach the engine through a queue, played at the next block's start (MIDI
 * in arrives in the audio interrupt and goes straight to it). One writer, one reader: no lock */
#ifndef RING_PUBLISH
#define RING_PUBLISH() __asm__ volatile("" ::: "memory")
#endif
enum { SEV_ON, SEV_OFF, SEV_ALL, SEV_PRESET };
#define NEV 64u
static volatile uint32_t ev_q[NEV], ev_w, ev_r;
static void ev_post(uint32_t type, uint32_t a, uint32_t b)
{
    uint32_t w = ev_w;
    if (w - ev_r >= NEV)                 /* full (the audio stopped?): dropped */
        return;
    ev_q[w % NEV] = type << 24 | (a & 0xFFFFu) << 8 | (b & 0xFFu);
    RING_PUBLISH();
    ev_w = w + 1u;
}

static void note_on(int32_t note, uint32_t vel) { ev_post(SEV_ON, (uint32_t)note, vel); }
static void note_off(int32_t note) { ev_post(SEV_OFF, (uint32_t)note, 0); }

static volatile uint8_t muted;           /* app_panic: silence until the next start */
static volatile int32_t sounding = -1;   /* the note the engine plays (-1: none held), for the screen and the tests */
static float gain_now;                   /* glides to MASTER: no step at a block's edge */

static volatile uint32_t midi_last, midi_last_port, midi_count;   /* the last message in (shown), and how many */
static void midi_in(void)                    /* audio interrupt: the packets that came in */
{
    uint32_t pkt;
    int port;
    while (plat_midi_in(&pkt, &port)) {
        uint32_t st = (pkt >> 8) & 0xFFu, d1 = (pkt >> 16) & 0x7Fu, d2 = pkt >> 24;
        if (st != 0xF8u && st != 0xFEu) {    /* (clock and active sensing would flood the screen) */
            midi_last = pkt;
            midi_last_port = (uint32_t)port;
            midi_count++;
        }
        if ((st & 0xF0u) == 0x90u && d2)
            splfm_note_on(&syn, (int32_t)d1, (float)d2 / 127.0f);
        else if ((st & 0xF0u) == 0x80u || (st & 0xF0u) == 0x90u)
            splfm_note_off(&syn, (int32_t)d1);
        else if ((st & 0xF0u) == 0xE0u)      /* pitch bend: +-2 semitones */
            splfm_bend(&syn, (float)((int32_t)(d1 | (d2 & 0x7Fu) << 7) - 8192) * (2.0f / 8192.0f));
        else if ((st & 0xF0u) == 0xB0u && (d1 == 120u || d1 == 123u))   /* all sound / all notes off */
            splfm_all_off(&syn);
    }
}

static void ev_drain(void)                   /* audio interrupt: the main loop's events, in order */
{
    uint32_t r = ev_r;
    while (r != ev_w) {
        uint32_t e = ev_q[r % NEV], a = (e >> 8) & 0xFFFFu, b = e & 0xFFu;
        switch (e >> 24) {
        case SEV_ON: splfm_note_on(&syn, (int32_t)a, (float)b / 127.0f); break;
        case SEV_OFF: splfm_note_off(&syn, (int32_t)a); break;
        case SEV_ALL: splfm_all_off(&syn); break;
        case SEV_PRESET:
            if (a < SPLFM_NPRESETS)
                splfm_patch(&syn, SPLFM_PRESETS[a].v);
            break;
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

void app_render(int32_t *lr, uint32_t n, uint32_t master_q12)
{
    float l[SPLFM_BLOCK], r[SPLFM_BLOCK];
    float gain = (float)master_q12 / 4096.0f * 8388607.0f;   /* MASTER, read once a block; full scale 24-bit */
    uint32_t i, k;
    ev_drain();
    midi_in();
    for (k = 0; k < n; k += SPLFM_BLOCK) {   /* the browser's control rate: 128 frames (APP_BLOCK is 256) */
        uint32_t m = n - k < SPLFM_BLOCK ? n - k : SPLFM_BLOCK;
        float mono[SPLFM_BLOCK];
        uint32_t t0 = plat_ticks24(), t1, t2, t3;
        splfm_voice_begin(&syn);             /* (splfm_process, in its stages, each timed) */
        splfm_voice_render(&syn, mono, m);
        t1 = plat_ticks24();
        splfm_fx(&syn, mono, l, r, m);
        t2 = plat_ticks24();
        splfm_limit(&syn, l, r, m, 0.98f);   /* (the browser's bus has a limiter: this stands in for it) */
        t3 = plat_ticks24();
        dsp_ticks[DSP_VOICE] += t1 - t0;
        dsp_ticks[DSP_FX] += t2 - t1;
        dsp_ticks[DSP_LIMIT] += t3 - t2;
        dsp_frames += m;
        for (i = 0; i < m; i++) {
            gain_now += (gain - gain_now) * 0.004f;   /* ~5 ms: turning MASTER does not click */
            lr[2u * (k + i)] = muted ? 0 : (int32_t)(l[i] * gain_now);
            lr[2u * (k + i) + 1u] = muted ? 0 : (int32_t)(r[i] * gain_now);
        }
    }
    sounding = syn.nheld ? syn.note : -1;
}

void app_panic(void)
{
    muted = 1;
    sounding = -1;
}

/* --------------------------------------------------------------- settings --- */
static void settings_defaults(void)
{
    set.magic = SET_MAGIC;
    set.octave = 0;
    set.preset = 0;
    set.ble_off = 0;
}

static void settings_load(void)          /* the saved settings, or the defaults when there are none or they are wrong */
{
    if (plat_store_load(OBJ_SETTINGS, &set, sizeof set) != (int)sizeof set || set.magic != SET_MAGIC
        || set.octave < -2 || set.octave > 2 || set.preset >= SPLFM_NPRESETS || set.ble_off > 1u)
        settings_defaults();
}

void app_init(void)                      /* the engine, then the saved settings and their preset */
{
    splfm_tables(wt, dly.scratch);
    splfm_init(&syn, (float)SR, wt, dly.d[0], dly.d[1]);
    settings_load();
    splfm_patch(&syn, SPLFM_PRESETS[set.preset].v);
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
        upper(SPLFM_PRESETS[set.preset].name, o2);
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

static void input(void)
{
    uint32_t keys, btn = plat_buttons(), k;
    int32_t e;
    touch_poll();                            /* the sensed keys' presses, velocities and pressure */
    keys = touch_keys();
    for (k = 0; k < NKEYS; k++) {            /* key 0 is F3 (MIDI 53) */
        uint32_t bit = 1u << k, v;
        int32_t note = 53 + (int32_t)k + 12 * set.octave;
        if ((keys & bit) && !(ui.keys & bit)) {
            v = touch_vel(k);
            ui.vel[k] = (uint8_t)v;
            ui.prs[k] = 0;
            ui.last_key = (int32_t)k;
            note_on(note, v);
            plat_midi_send(0x09u | 0x90u << 8 | (uint32_t)note << 16 | v << 24, TO_USB | TO_BLE);   /* BLE: if built with it */
        } else if (!(keys & bit) && (ui.keys & bit)) {
            ui.prs[k] = 0;
            note_off(note);
            plat_midi_send(0x08u | 0x80u << 8 | (uint32_t)note << 16, TO_USB | TO_BLE);
        } else if ((keys & bit) && touch_pressure(k) != ui.prs[k]) {   /* pressure: poly aftertouch */
            ui.prs[k] = touch_pressure(k);
            ui.redraw = 1;
            plat_midi_send(0x0Au | 0xA0u << 8 | (uint32_t)note << 16 | (uint32_t)ui.prs[k] << 24, TO_USB | TO_BLE);
        }
    }
    for (k = 0; k < NB; k++) {               /* a button pressed: its name, and what it does here */
        uint32_t bit = 1u << k;
        if (!(btn & bit) || (ui.btn & bit))
            continue;
        if (k == B_OCTDN)
            octave_step(-1);
        else if (k == B_OCTUP)
            octave_step(1);
        else if (k == B_REC && FM1B_BLE)
            ui.rec_t = plat_ms();                /* a press: on release (a hold switches Bluetooth) */
        else if (k == B_SAVE) {
            if (plat_store_save(OBJ_SETTINGS, &set, sizeof set) == 0) {
                set_dirty = 0;
                app_say("SAVED", "");
            } else {
                app_say("SAVE", "FAILED");
            }
        } else {
            app_say("BUTTON", BTN_NAME[k]);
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
            if (FM1B_BLE_CENTRAL && !set.ble_off)
                ble_device_button();
            else
                app_say("BUTTON", "REC");
        }
    }
    for (k = 0; k < NE; k++) {               /* an encoder turned: its count; PRESET the preset */
        char t[12];
        if ((e = plat_enc((int)k)) == 0)
            continue;
        ui.turns[k] += e;
        ui.turned_at[k] = plat_ms();
        ui.redraw = 1;
        if (k == EN_ALGO && FM1B_BLE_CENTRAL && ui.looking) {
            btdev_choose(btdev_pick() + e);
            ble_device_say();
        } else if (k == EN_PRESET) {         /* the next / previous preset, round */
            char name[24];
            set.preset = (uint8_t)(((int32_t)set.preset + e % (int32_t)SPLFM_NPRESETS + (int32_t)SPLFM_NPRESETS) %
                                   (int32_t)SPLFM_NPRESETS);
            set_dirty = 1;
            ev_post(SEV_PRESET, set.preset, 0);
            upper(SPLFM_PRESETS[set.preset].name, name);
            app_say("PRESET", name);
        } else {
            int_text(ui.turns[k], t);
            app_say(ENC_NAME[k], t);
        }
    }
    if (keys != ui.keys || btn != ui.btn)
        ui.redraw = 1;
    ui.keys = keys;
    ui.btn = btn;
    plat_glow(1);                            /* the unlit buttons glow, readable in the dark */
    plat_leds(btn | (set_dirty ? 1u << B_SAVE : 0u), keys);
}

void app_input_only(void) { input(); }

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

static void cell(int32_t x, int32_t y, int32_t w, const char *s, int on)   /* a labelled box, lit when on */
{
    cv_rect(x, y, w, 18, on ? C_HI : C_LINE);
    cv_text(x + (w - text_w(&FONT_XS, s)) / 2, y + 2, &FONT_XS, s, on ? C_BLACK : C_GRAY);
}

static void key_cell(int32_t x, int32_t y, int32_t w, int32_t h, uint32_t k, uint16_t off)
{
    int32_t v, p;
    cv_rect(x, y, w, h, off);
    if (!(ui.keys >> k & 1u))
        return;
    v = (ui.vel[k] * h + 126) / 127;
    p = (ui.prs[k] * h + 126) / 127;
    cv_rect(x, y + h - v, w, v, C_HI);
    if (p)
        cv_rect(x + 2, y + h - p, w - 4, p, C_WHITE);
}

static void draw(void)
{
    char t[24];
    int32_t note = sounding;
    uint32_t i, now = plat_ms(), pct = plat_master() * 100u / 4096u;
    static const uint8_t WK[16] = PLAT_WHITE_KEYS, BK[11] = PLAT_BLACK_KEYS;
    /* the header: the name and the note, or a message for a moment */
    cv_begin(240, 32, C_BLACK);
    if (now < ui.msg_until) {
        int32_t x = cv_text(10, 6, &FONT_B, ui.msg[0], C_WHITE);
        cv_text(x + 8, 6, &FONT_B, ui.msg[1], C_HI);
    } else {
        int32_t x = cv_text(10, 6, &FONT_B, APP_NAME, C_WHITE);
        if (FM1B_BLE)                        /* Bluetooth: grey while it waits, lit while a computer is connected */
            x = cv_text(x + 8, 10, &FONT_XS, "BLE", plat_ble_connected() ? C_HI : C_DIM);
        if (FM1B_BLE_CENTRAL)                /* a Bluetooth MIDI device: lit while connected */
            cv_text(x + 6, 10, &FONT_XS, "DEV", plat_ble_device() == BLE_DEV_READY ? C_HI : C_DIM);
        if (note >= 0) {                     /* the note, and the last key's velocity and pressure */
            int32_t x;
            note_name(note, t);
            x = 230 - text_w(&FONT_B, t);
            cv_text(x, 6, &FONT_B, t, C_HI);
            if (ui.keys >> ui.last_key & 1u) {
                char n[24] = "V ";
                int_text(ui.vel[ui.last_key], t);
                text_cat(n, t);
                text_cat(n, "  P ");
                int_text(ui.prs[ui.last_key], t);
                text_cat(n, t);
                cv_text(x - 12 - text_w(&FONT_XS, n), 10, &FONT_XS, n, C_GRAY);
            }
        }
    }
    cv_blit(0, 0);
    /* the buttons, 4 to a row, lit while held; the encoders and their counts, lit for a moment after a turn */
    cv_begin(240, 144, C_BLACK);
    for (i = 0; i < NB; i++)
        cell(4 + (int32_t)(i % 4u) * 58, (int32_t)(i / 4u) * 21, 56, BTN_NAME[i], (ui.btn >> i) & 1u);
    for (i = 0; i < NE; i++) {
        int32_t x = 4 + (int32_t)(i % 4u) * 58, y = 88 + (int32_t)(i / 4u) * 28;
        int lit = ui.turned_at[i] && now - ui.turned_at[i] < 300u;
        cv_text(x, y, &FONT_XS, ENC_NAME[i], lit ? C_HI : C_GRAY);
        int_text(ui.turns[i], t);
        cv_text(x, y + 13, &FONT_XS, t, lit ? C_WHITE : C_DIM);
    }
    {                                        /* the CPU breakdown, in the free slot after K4: voice, fx, limiter % */
        static const char *const DSP_NAME[DSP_N] = {"VC", "FX", "LM"};
        for (i = 0; i < DSP_N; i++) {
            cv_text(178 + (int32_t)i * 20, 116, &FONT_XS, DSP_NAME[i], C_GRAY);
            int_text(dsp_pct[i], t);
            cv_text(178 + (int32_t)i * 20, 129, &FONT_XS, t, C_WHITE);
        }
    }
    cv_blit(0, 36);
    /* the keys, black above white: a held key fills to its velocity (amber), its pressure over that (white) */
    cv_begin(240, 60, C_BLACK);
    for (i = 0; i < 16u; i++)
        key_cell(4 + (int32_t)i * 14, 14, 13, 14, WK[i], C_DIM);
    for (i = 0; i < 11u; i++) {
        static const uint8_t AT[11] = {0, 1, 2, 4, 5, 7, 8, 9, 11, 12, 14};   /* the white key each one follows */
        key_cell(4 + (int32_t)AT[i] * 14 + 8, 0, 11, 12, BK[i], C_LINE);
    }
    octave_text(t);
    cv_text(4, 36, &FONT_XS, "OCT", C_GRAY);
    cv_text(30, 36, &FONT_XS, t, C_HI);
    {                                        /* the preset: its number and name */
        char name[24];
        t[0] = (char)('0' + (set.preset + 1u) / 10u);
        t[1] = (char)('0' + (set.preset + 1u) % 10u);
        t[2] = 0;
        upper(SPLFM_PRESETS[set.preset].name, name);
        cv_text(52, 36, &FONT_XS, t, C_GRAY);
        cv_text(68, 36, &FONT_XS, name, C_HI);
    }
    if (midi_count) {                        /* the last MIDI message in, and where from */
        static const char *const PORT[NPORTS] = {"USB", "BLE", "TRS"};
        static const char HEX[] = "0123456789ABCDEF";
        uint32_t m = midi_last, b;
        char h[12];
        for (b = 0; b < 3u; b++) {
            uint32_t v = (m >> (8u + 8u * b)) & 0xFFu;
            h[3 * b] = HEX[v >> 4];
            h[3 * b + 1] = HEX[v & 15u];
            h[3 * b + 2] = b < 2u ? ' ' : 0;
        }
        cv_text(4, 48, &FONT_XS, "MIDI IN", C_GRAY);
        cv_text(52, 48, &FONT_XS, midi_last_port < NPORTS ? PORT[midi_last_port] : "", C_HI);
        cv_text(82, 48, &FONT_XS, h, C_WHITE);
    }
    cv_text(178, 36, &FONT_XS, "VOL", C_GRAY);
    int_text((int32_t)pct, t);
    text_cat(t, "%");
    cv_text(204, 36, &FONT_XS, t, C_HI);
    cv_text(178, 48, &FONT_XS, "CPU", C_GRAY);   /* the render's share of its budget (plat_cpu_pct) */
    int_text((int32_t)plat_cpu_pct(), t);
    text_cat(t, "%");
    cv_text(204, 48, &FONT_XS, t, C_WHITE);
    cv_blit(0, 180);
}

void app_ui_init(void)
{
    touch_on(1);                             /* velocity and pressure: the keys' readings on */
    lcd_fill(0, 0, 240, 240, C_BLACK);
    ui.redraw = 1;
}

void app_frame(void)
{
    static uint32_t last_pct, lit_until, last_ble, last_midi, last_cpu, cpu_at;
    static int32_t last_note = -2;
    uint32_t i, now = plat_ms(), pct = plat_master() * 100u / 4096u;
    input();
    speak();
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
        if (plat_cpu_pct() != last_cpu || was[0] != dsp_pct[0] || was[1] != dsp_pct[1] || was[2] != dsp_pct[2])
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
    if (ui.redraw) {
        ui.redraw = 0;
        draw();
    }
}

/* ------------------------------------------------------------ companion --- */
/* the computer's side (fm1.toml companion = true: docs/COMPANION.md): the saved settings are a file a page can
 * download and send back (app.h APP_FILE_OBJS); the platform checks a file whole before it saves it */
int app_file_busy(void) { return 0; }   /* (nothing plays on its own here: a file may come at any time) */
void app_file_changed(uint32_t obj)      /* the computer replaced the settings: use them */
{
    if (obj != OBJ_SETTINGS)
        return;
    settings_load();
    ev_post(SEV_PRESET, set.preset, 0);
    set_dirty = 0;
    ui.redraw = 1;
}

#ifdef PLAT_HOST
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
    else if (!strncmp(what, "turns", 5))    /* turnsN: encoder N's count (plat.h EN_*) */
        *got = ui.turns[atoi(what + 5) % NE];
    else
        return 0;
    return 1;
}
#endif
