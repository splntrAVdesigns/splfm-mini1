/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 SPLNTR (splntrAVdesigns) */
/* SPLFM's screen and controls (Phase F3's UI, as the mockups approved on Dec 26): the Play view and the five pages of
 * SPLFM Mini on splntr-microtools.com/lab (OSC, FM, ENV, LFO, FX), each with the Lab's display, its four knobs on
 * K1-K4 and its two switches on SELECT and ALGO. The displays take one of the Lab's five palettes (ALGO on the Play
 * view, saved with SAVE); the chrome stays SPLNTR cyan, as on the Lab page.
 * Part of app.c (included there, in the unity build): the engine, the queue to it and the settings are in scope. */

static int32_t iround(float v) { return (int32_t)(v < 0.0f ? v - 0.5f : v + 0.5f); }

/* ------------------------------------------------------------------ pages --- */
enum { PG_PLAY, PG_OSC, PG_FM, PG_ENV, PG_LFO, PG_FX, PG_VOICE, PG_SUB, PG_FILTER, PG_MENV, PG_MATRIX, PG_LFO2, PG_SPACE, PG_GLOBAL, PG_ARP, PG_SEQ, PG_BANKS, PG_N };
typedef struct {
    const char *tab, *title;
    int8_t knob[4];                      /* K1-K4: SPLFM_* ids, -1 free */
    int8_t chip[2];                      /* SELECT, ALGO */
} page_t;
static const page_t PAGES[PG_N] = {
    {"PLAY", "", {-1, -1, -1, -1}, {-1, -1}},
    {"OSC", "WAVETABLE", {SPLFM_WT_POS, SPLFM_SEMI, SPLFM_FINE, SPLFM_LEVEL}, {SPLFM_TABLE, SPLFM_WARP}},
    {"FM", "FM OPERATOR  B > A", {SPLFM_RATIO, SPLFM_FM_AMOUNT, SPLFM_FM_FEEDBACK, SPLFM_OP_ENV}, {SPLFM_GLIDE_MODE, SPLFM_GLIDE_TIME}},
    {"ENV", "AMP ENVELOPE  ADSR", {SPLFM_ATTACK, SPLFM_DECAY, SPLFM_SUSTAIN, SPLFM_RELEASE}, {SPLFM_RETRIG, -1}},
    {"LFO", "LFO 1", {SPLFM_LFO_RATE, SPLFM_LFO_AMOUNT, SPLFM_LFO_SYNC, SPLFM_BPM}, {SPLFM_LFO_DEST, SPLFM_LFO_SHAPE}},
    {"FX", "FILTER  DRIVE  DELAY", {SPLFM_CUTOFF, SPLFM_RES, SPLFM_DRIVE, SPLFM_MIX}, {SPLFM_DELAY_TIME, SPLFM_FEEDBACK}},
    {"VOICE", "VOICES  UNISON", {SPLFM_UNISON, SPLFM_DETUNE, SPLFM_SPREAD, SPLFM_WARP_AMT}, {SPLFM_VOICES, SPLFM_OCTAVE}},
    {"SUB", "SUB OSC  NOISE", {SPLFM_SUB_LEVEL, SPLFM_NOISE_LEVEL, SPLFM_NOISE_COLOR, SPLFM_NOISE_TRACK}, {SPLFM_SUB_OCT, SPLFM_SUB_SHAPE}},
    {"FILTER", "FILTER", {SPLFM_CUTOFF, SPLFM_RES, SPLFM_FILTER_DRIVE, SPLFM_KEY_TRACK}, {SPLFM_FILTER_TYPE, -1}},
    {"MOD ENV", "MOD ENVELOPE  ADSR", {SPLFM_MENV_ATTACK, SPLFM_MENV_DECAY, SPLFM_MENV_SUSTAIN, SPLFM_MENV_RELEASE},
     {SPLFM_MENV_DEST, SPLFM_MENV_AMT}},
    {"MATRIX", "MOD MATRIX", {-1, -1, -1, -1}, {-1, -1}},   /* (its knobs are the slot's: page_of) */
    {"LFO 2", "LFO 2", {SPLFM_LFO2_RATE, SPLFM_LFO2_SYNC, SPLFM_LFO2_SHAPE, SPLFM_LFO2_MODE}, {SPLFM_LFO2_DEST, SPLFM_LFO2_AMT}},
    {"SPACE", "CHORUS  REVERB  OTT", {SPLFM_CHORUS_MIX, SPLFM_REVERB_MIX, SPLFM_REVERB_SIZE, SPLFM_OTT},
     {SPLFM_DELAY_SYNC, SPLFM_CHORUS_RATE}},
    {"GLO", "GLOBAL  TEMPO  MIDI", {SPLFM_BPM, SPLFM_SWING, SPLFM_MIDI_CH, SPLFM_SYNC}, {SPLFM_SCALE, SPLFM_ROOT}},
    {"ARP", "ARPEGGIATOR", {SPLFM_ARP_RATE, SPLFM_ARP_OCT, SPLFM_ARP_GATE, SPLFM_SWING}, {SPLFM_ARP_MODE, -1}},
    {"SEQ", "STEP SEQUENCER", {-1, -1, -1, -1}, {-1, -1}},   /* (its knobs are the pattern's: seq_knob) */
    {"BANKS", "PRESET BANKS", {-1, -1, -1, -1}, {-1, -1}},   /* (GLO's third page: PRESET picks the bank) */
};
/* the button that opens each page (pressed again, or HOME: the Play view). EDIT and SEL are handled first, in
 * ui_button: SEL cycles the five modules and EDIT the open module's pages (module_step) */
static const uint8_t PAGE_BTN[PG_N] = {B_HOME, B_EDIT, B_SEL, B_ENV, B_LFO, B_FX, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu,
                                       0xFFu, B_GLO, 0xFFu, B_SEQ, 0xFFu};
/* the second (and third) pages: FILTER is FX's, MOD ENV is ENV's, LFO 2 and MATRIX are LFO's, VOICE and SUB EDIT's. Each
 * shows in its first page's tab */
static uint32_t page_parent(uint32_t pgi)
{
    switch (pgi) {
    case PG_VOICE: case PG_SUB: return PG_OSC;
    case PG_FILTER: case PG_SPACE: return PG_FX;
    case PG_MENV: return PG_ENV;
    case PG_LFO2: case PG_MATRIX: return PG_LFO;
    default: return pgi;
    }
}

/* the parameters as the Lab names and shows them (params.ts) */
static const char *const P_LABEL[SPLFM_NPARAM] = {
    "WT POS", "SEMI", "FINE", "LEVEL", "OCT", "RETRIG", "RATIO", "AMOUNT", "FEEDBK", "OP ENV",
    "ATTACK", "DECAY", "SUSTAIN", "RELEASE", "RATE", "AMOUNT", "DEST", "SHAPE",
    "CUTOFF", "RES", "DRIVE", "DLY MIX", "TIME", "FEEDBK", "MODE", "UNISON", "DETUNE", "SPREAD",
    "SUB", "OCT", "WAVE", "NOISE", "COLOR", "KEY TRK", "TABLE", "WARP", "WARP", "TYPE", "DRIVE", "KEY TRK",
    "ATTACK", "DECAY", "SUSTAIN", "RELEASE", "TO", "AMT",
    "SOURCE", "TARGET", "AMOUNT",
    "SOURCE", "TARGET", "AMOUNT",
    "SOURCE", "TARGET", "AMOUNT",
    "SOURCE", "TARGET", "AMOUNT",
    "SOURCE", "TARGET", "AMOUNT",
    "SOURCE", "TARGET", "AMOUNT",
    "SOURCE", "TARGET", "AMOUNT",
    "SOURCE", "TARGET", "AMOUNT",
    "SYNC", "RATE", "SHAPE", "SYNC", "MODE", "TO", "AMT", "BPM", "GLIDE", "TIME",
    "CHORUS", "RATE", "REVERB", "SIZE", "OTT", "SYNC",
    "SWING", "MODE", "RATE", "OCT", "GATE", "MIDI CH", "SCALE", "ROOT", "CLOCK"};
static uint32_t p_exp(uint32_t id)       /* knob travel is logarithmic (times, frequencies) */
{
    return id == SPLFM_ATTACK || id == SPLFM_DECAY || id == SPLFM_RELEASE || id == SPLFM_LFO_RATE || id == SPLFM_CUTOFF ||
           id == SPLFM_MENV_ATTACK || id == SPLFM_MENV_DECAY || id == SPLFM_MENV_RELEASE || id == SPLFM_LFO2_RATE ||
           id == SPLFM_GLIDE_TIME || id == SPLFM_CHORUS_RATE;
}

/* ---------------------------------------------------------------- palettes --- */
/* the Lab's palettes (src/lib/lab/palettes.ts): low, mid, high */
#define NPAL 5u
static const char *const PAL_NAME[NPAL] = {"CYBER", "ACID", "SUNSET", "ULTRAVIOLET", "TOXIC"};
static const uint8_t PAL_RGB[NPAL][3][3] = {
    {{0x00, 0xF0, 0xFF}, {0x7A, 0x5C, 0xFF}, {0xFF, 0x2B, 0xD6}},
    {{0xC6, 0xFF, 0x00}, {0x3D, 0xFF, 0xB0}, {0x00, 0xE5, 0xFF}},
    {{0xFF, 0xD2, 0x3F}, {0xFF, 0x6B, 0x3D}, {0xFF, 0x2E, 0x88}},
    {{0x3D, 0x5C, 0xFF}, {0x9B, 0x3D, 0xFF}, {0xFF, 0x3D, 0xF2}},
    {{0x39, 0xFF, 0x14}, {0xB8, 0xFF, 0x2E}, {0xFF, 0xF0, 0x1F}}};

#define C_BG RGB(5, 6, 8)
#define C_BOX RGB(7, 8, 10)
#define C_BORDER RGB(46, 52, 63)
#define C_GRID RGB(29, 34, 42)
#define C_TXT RGB(242, 245, 247)
#define C_LBL RGB(170, 179, 193)
#define C_LBL2 RGB(138, 148, 162)
#define C_TRACK RGB(44, 50, 60)
#define C_CYAN RGB(34, 211, 238)
#define C_LITBG RGB(14, 35, 41)
#define C_CHIP RGB(12, 14, 17)
#define C_CHIPBD RGB(52, 59, 71)
#define C_BACK RGB(66, 76, 94)

#define VW 224                           /* a display's width */
static uint16_t grad[VW], glow[VW];      /* the palette across a display, and its halo */

static uint16_t mix565(uint32_t r, uint32_t g, uint32_t b) { return RGB(r > 255u ? 255u : r, g > 255u ? 255u : g, b > 255u ? 255u : b); }
static uint16_t scale565(uint16_t c, uint32_t f)   /* c times f/256 */
{
    uint32_t r = (c >> 11) & 31u, g = (c >> 5) & 63u, b = c & 31u;
    return (uint16_t)(((r * f) >> 8) << 11 | ((g * f) >> 8) << 5 | ((b * f) >> 8));
}
static uint16_t white_mix(uint16_t c)   /* halfway to white: the bright core of a line */
{
    uint32_t r = (c >> 11) & 31u, g = (c >> 5) & 63u, b = c & 31u;
    return (uint16_t)(((r + 31u) / 2u) << 11 | ((g + 63u) / 2u) << 5 | ((b + 31u) / 2u));
}
static void palette_build(uint32_t p)
{
    uint32_t i;
    for (i = 0; i < VW; i++) {
        uint32_t t = i * 512u / (VW - 1u), s = t < 256u ? 0u : 1u, u = t - s * 256u, k, c[3];
        for (k = 0; k < 3u; k++)
            c[k] = (PAL_RGB[p][s][k] * (256u - u) + PAL_RGB[p][s + 1u][k] * u) >> 8;
        grad[i] = mix565(c[0], c[1], c[2]);
        glow[i] = scale565(grad[i], 60u);
    }
}

/* ---------------------------------------------------------------- the state --- */
static struct {
    uint8_t page, last_page;             /* the page shown, and the last page (the knobs on the Play view are its) */
    uint8_t view;                        /* the Play view: 0 scope + bars, 1 scope, 2 bars (SELECT) */
    uint8_t detail;                      /* GLO: the CPU breakdown in the footer */
    float p[SPLFM_NPARAM];               /* the patch as the engine has it (the main loop's copy) */
    int32_t flash_id;                    /* the parameter turned last: its value top right for a moment */
    uint32_t flash_until;
    float trail[3][2];                   /* the X/Y puck's last places */
    float bars[28];
    float scope_gain;
    uint32_t live_at;                    /* the last redraw of a moving display */
    uint32_t intro, intro_t0;            /* the intro plays (1), since when */
    uint32_t slot;                       /* MATRIX: the slot on the knobs (SELECT) */
    uint32_t seq_cur;                    /* SEQ: the step on the knobs (step entry: the next to fill) */
    int32_t seq_knob, seq_until;         /* SEQ: the knob turned last, lit until */
    /* the live pages (OSC, FM, ENV, MOD ENV): what they last drew, so the last frame after the sound stops is drawn at
     * rest; FM's playhead (cycles across its picture) and when it last moved; OSC's level meter (dB) and its peak */
    uint8_t viz_shown;
    uint32_t fm_at;
    float fm_ph, lvl, lvl_pk;
    uint32_t pk_at;
} pg = {PG_PLAY, PG_OSC, 0, 0, {0}, -1, 0, {{0}}, {0}, 8.0f, 0, 0, 0, 0, 0, -1, 0, 0, 0, 0.0f, -60.0f, -60.0f, 0};

/* a page's knobs and switches: MATRIX's are its slot's */
static page_t page_of(uint32_t pgi)
{
    page_t p = PAGES[pgi];
    if (pgi == PG_MATRIX) {
        p.knob[0] = (int8_t)SPLFM_MOD_SRC(pg.slot);
        p.knob[1] = (int8_t)SPLFM_MOD_DEST(pg.slot);
        p.knob[2] = (int8_t)SPLFM_MOD_AMT(pg.slot);
    }
    return p;
}

static void patch_from_preset(void)
{
    uint32_t i;
    for (i = 0; i < SPLFM_NPARAM; i++)
        pg.p[i] = is_global(i) ? global_get(i) : preset_v(set.preset)[i];
}

/* -------------------------------------------------------------- the values --- */
static void fix_text(float v, uint32_t dec, char *b)   /* v with dec decimals */
{
    static const int32_t P10[3] = {1, 10, 100};
    int32_t n = (int32_t)(v * (float)P10[dec] + (v < 0 ? -0.5f : 0.5f)), w;
    char t[12];
    if (n < 0) {
        *b++ = '-';
        n = -n;
    }
    w = n / P10[dec];
    int_text(w, t);
    b[0] = 0;
    text_cat(b, t);
    if (dec) {
        uint32_t i, f = (uint32_t)(n % P10[dec]);
        char *e = b;
        while (*e)
            e++;
        *e++ = '.';
        for (i = dec; i-- > 0;) {
            e[i] = (char)('0' + f % 10u);
            f /= 10u;
        }
        e[dec] = 0;
    }
}

static void p_text(uint32_t id, float v, char *b)   /* params.ts fmt(), in the FM-1's letters */
{
    static const char *const DEST[4] = {"WT POS", "PITCH", "FM AMT", "CUTOFF"};
    static const char *const SHAPE[4] = {"SINE", "TRI", "SQUARE", "S+H"};
    static const char *const TIME[4] = {"1/16", "1/8", "1/8D", "1/4"};
    static const char *const FB[4] = {"20%", "35%", "50%", "70%"};
    static const char *const RATIO[10] = {"0.50", "1.00", "1.50", "2.00", "3.00", "4.00", "5.00", "6.00", "7.00", "8.00"};
    int32_t r = (int32_t)(v + (v < 0 ? -0.5f : 0.5f));
    char t[12];
    b[0] = 0;
    switch (id) {
    case SPLFM_SEMI: case SPLFM_FINE:
        if (r >= 0)
            text_cat(b, "+");
        int_text(r, t);
        text_cat(b, t);
        text_cat(b, id == SPLFM_SEMI ? " ST" : " CT");
        return;
    case SPLFM_OCTAVE:
        if (r > 0)
            text_cat(b, "+");
        int_text(r, t);
        text_cat(b, t);
        return;
    case SPLFM_RETRIG: text_cat(b, r ? "ON" : "OFF"); return;
    case SPLFM_RATIO: text_cat(b, RATIO[clamp(r, 0, 9)]); return;
    case SPLFM_LFO_DEST: text_cat(b, DEST[clamp(r, 0, 3)]); return;
    case SPLFM_LFO_SHAPE: case SPLFM_LFO2_SHAPE: text_cat(b, SHAPE[clamp(r, 0, 3)]); return;
    case SPLFM_LFO_SYNC: case SPLFM_LFO2_SYNC: case SPLFM_DELAY_SYNC: text_cat(b, SPLFM_SYNC_NAMES[clamp(r, 0, (int32_t)SPLFM_NSYNC - 1)]); return;
    case SPLFM_LFO2_MODE: text_cat(b, r ? "FREE" : "RETRIG"); return;
    case SPLFM_ARP_MODE: text_cat(b, SPLFM_ARP_MODE_NAMES[clamp(r, 0, 3)]); return;
    case SPLFM_ARP_RATE: text_cat(b, SPLFM_ARP_RATE_NAMES[clamp(r, 0, 5)]); return;
    case SPLFM_SCALE: text_cat(b, SPLFM_SCALE_NAMES[clamp(r, 0, 5)]); return;
    case SPLFM_ROOT: text_cat(b, SPLFM_NOTE_NAMES[clamp(r, 0, 11)]); return;
    case SPLFM_SYNC: text_cat(b, r == 1 ? "OUT" : r == 2 ? "IN" : "INT"); return;
    case SPLFM_ARP_OCT:
        int_text(clamp(r, 1, 4), t);
        text_cat(b, t);
        return;
    case SPLFM_MIDI_CH:
        if (r <= 0) {
            text_cat(b, "OMNI");
            return;
        }
        text_cat(b, "CH ");
        int_text(r, t);
        text_cat(b, t);
        return;
    case SPLFM_SWING:                    /* 0..50 %, as the Lab's */
        int_text(iround(v * 100.0f), t);
        text_cat(b, t);
        text_cat(b, "%");
        return;
    case SPLFM_GLIDE_MODE: text_cat(b, r == 2 ? "LEGATO" : r == 1 ? "ALWAYS" : "OFF"); return;
    case SPLFM_BPM:
        int_text(r, t);
        text_cat(b, t);
        text_cat(b, " BPM");
        return;
    case SPLFM_DELAY_TIME: text_cat(b, iround(pg.p[SPLFM_DELAY_SYNC]) > 0 ? "SYNC" : TIME[clamp(r, 0, 3)]); return;
    case SPLFM_FEEDBACK: text_cat(b, FB[clamp(r, 0, 3)]); return;
    case SPLFM_VOICES: text_cat(b, r == 2 ? "ECO 8" : r == 1 ? "POLY 4" : "MONO"); return;
    case SPLFM_TABLE: text_cat(b, SPLFM_TABLE_NAMES[clamp(r, 0, (int32_t)SPLFM_NTABLES - 1)]); return;
    case SPLFM_WARP: {
        static const char *const W[4] = {"OFF", "SYNC", "BEND+", "BEND-"};
        text_cat(b, W[clamp(r, 0, 3)]);
        return;
    }
    case SPLFM_FILTER_TYPE: {
        static const char *const T[5] = {"LP 12", "LP 24", "BP", "HP", "NOTCH"};
        text_cat(b, T[clamp(r, 0, 4)]);
        return;
    }
    case SPLFM_SUB_OCT: text_cat(b, r <= -2 ? "-2 OCT" : "-1 OCT"); return;
    case SPLFM_LFO2_AMT:
    case SPLFM_MENV_AMT:
        if (v > 0.0f) text_cat(b, "+");
        else if (v < 0.0f) text_cat(b, "-");
        int_text((int32_t)(fm_fabsf(v) * 100.0f + 0.5f), t);
        text_cat(b, t);
        text_cat(b, "%");
        return;
    case SPLFM_LFO2_DEST:
    case SPLFM_MENV_DEST: text_cat(b, SPLFM_MT_NAMES[clamp(r, 0, (int32_t)SPLFM_NMT - 1)]); return;
    case SPLFM_SUB_SHAPE: text_cat(b, r ? "SQR" : "SINE"); return;
    case SPLFM_UNISON:
        int_text(r, t);
        text_cat(b, t);
        if (iround(pg.p[SPLFM_VOICES]) == 2 && r > 1)        /* ECO plays no copies */
            text_cat(b, " OFF");
        else if (iround(pg.p[SPLFM_VOICES]) == 1 && r > (int32_t)syn.uni_cap) {   /* POLY: 4 at most */
            text_cat(b, " >");
            int_text((int32_t)syn.uni_cap, t);
            text_cat(b, t);
        }
        return;
    case SPLFM_DETUNE:
        int_text((int32_t)(v * 50.0f + 0.5f), t);
        text_cat(b, t);
        text_cat(b, " CT");
        return;
    case SPLFM_ATTACK: case SPLFM_DECAY: case SPLFM_RELEASE:
    case SPLFM_MENV_ATTACK: case SPLFM_MENV_DECAY: case SPLFM_MENV_RELEASE: case SPLFM_GLIDE_TIME:
        if (v < 1.0f) {
            int_text((int32_t)(v * 1000.0f + 0.5f), t);
            text_cat(b, t);
            text_cat(b, " MS");
        } else {
            fix_text(v, 2, t);
            text_cat(b, t);
            text_cat(b, " S");
        }
        return;
    case SPLFM_LFO_RATE: case SPLFM_LFO2_RATE: case SPLFM_CHORUS_RATE:
        if (id != SPLFM_CHORUS_RATE && iround(pg.p[id == SPLFM_LFO_RATE ? SPLFM_LFO_SYNC : SPLFM_LFO2_SYNC]) > 0) {
            text_cat(b, "SYNC");
            return;
        }
        fix_text(v, v < 10.0f ? 2u : 1u, t);
        text_cat(b, t);
        text_cat(b, " HZ");
        return;
    case SPLFM_CUTOFF:
        if (v >= 1000.0f) {
            fix_text(v / 1000.0f, v >= 10000.0f ? 0u : 1u, t);
            text_cat(b, t);
            text_cat(b, " KHZ");
        } else {
            int_text((int32_t)(v + 0.5f), t);
            text_cat(b, t);
            text_cat(b, " HZ");
        }
        return;
    default:
        if (id >= SPLFM_MOD_BASE && id < SPLFM_LFO_SYNC) {   /* the matrix's: as the MOD ENV's route */
            uint32_t f = (id - SPLFM_MOD_BASE) % 3u;
            if (f == 0u) {
                text_cat(b, SPLFM_MSRC_NAMES[clamp(r, 0, (int32_t)SPLFM_NMSRC - 1)]);
                return;
            }
            p_text(f == 1u ? SPLFM_MENV_DEST : SPLFM_MENV_AMT, v, b);
            return;
        }
        /* the 0..1 ones */
        int_text((int32_t)(v * 100.0f + 0.5f), t);
        text_cat(b, t);
        text_cat(b, "%");
        return;
    }
}

static float p_norm(uint32_t id, float v)   /* toNorm */
{
    const splfm_param_t *d = &SPLFM_PARAMS[id];
    if (p_exp(id))
        return fm_logf(v / d->min) / fm_logf(d->max / d->min);
    return (v - d->min) / (d->max - d->min);
}
static float p_from_norm(uint32_t id, float n)   /* fromNorm */
{
    const splfm_param_t *d = &SPLFM_PARAMS[id];
    float t = fm_clampf(n, 0.0f, 1.0f);
    float v = p_exp(id) ? d->min * fm_powf(d->max / d->min, t) : d->min + t * (d->max - d->min);
    if (d->step > 0.0f)
        v = (float)(int32_t)(v / d->step + (v < 0 ? -0.5f : 0.5f)) * d->step;
    return v;
}

static void p_set(uint32_t id, float v)  /* the main loop's copy, and the engine through the queue */
{
    const splfm_param_t *d = &SPLFM_PARAMS[id];
    char t[20], s[32];
    pg.p[id] = fm_clampf(v, d->min, d->max);
    ev_post_param(id, pg.p[id]);
    if (is_global(id))                   /* (a global setting: kept over presets, saved with SAVE) */
        global_put(id, pg.p[id]);
    pg.flash_id = (int32_t)id;
    pg.flash_until = plat_ms() + 1500u;
    if (id == SPLFM_DRIVE || id == SPLFM_MIX) {   /* the puck's trail */
        pg.trail[2][0] = pg.trail[1][0], pg.trail[2][1] = pg.trail[1][1];
        pg.trail[1][0] = pg.trail[0][0], pg.trail[1][1] = pg.trail[0][1];
        pg.trail[0][0] = pg.p[SPLFM_DRIVE], pg.trail[0][1] = pg.p[SPLFM_MIX];
    }
    ui.redraw = 1;
    if (ann_on()) {                      /* a screen reader hears the change */
        p_text(id, pg.p[id], t);
        s[0] = 0;
        text_cat(s, P_LABEL[id]);
        text_cat(s, " ");
        text_cat(s, t);
        ann_say(s, 0, ANN_NOW);
    }
}

static void knob_turn(uint32_t id, int32_t e)   /* a knob: 1 % of its travel a detent, or a step */
{
    const splfm_param_t *d = &SPLFM_PARAMS[id];
    if (d->step > 0.0f)
        p_set(id, pg.p[id] + (float)e * d->step);
    else
        p_set(id, p_from_norm(id, p_norm(id, pg.p[id]) + (float)e * 0.01f));
}
static void chip_turn(uint32_t id, int32_t e)   /* a switch: round its choices */
{
    const splfm_param_t *d = &SPLFM_PARAMS[id];
    int32_t n = (int32_t)(d->max - d->min) + 1, r = (int32_t)(pg.p[id] - d->min + 0.5f);
    r = ((r + e) % n + n) % n;
    p_set(id, d->min + (float)r);
}

/* ----------------------------------------------------------------- drawing --- */
static void frame_rect(int32_t x, int32_t y, int32_t w, int32_t h, uint16_t fill, uint16_t edge)
{
    cv_rect(x, y, w, h, edge);
    cv_rect(x + 1, y + 1, w - 2, h - 2, fill);
}

static void ui_grid(int32_t x, int32_t y, int32_t w, int32_t h, int32_t sx, int32_t sy)
{
    int32_t i;
    for (i = x + sx; i < x + w; i += sx)
        cv_rect(i, y + 1, 1, h - 2, C_GRID);
    for (i = y + sy; i < y + h; i += sy)
        cv_rect(x + 1, i, w - 2, 1, C_GRID);
}

/* a curve's row in sixteenths of a pixel (ui_curve's points) */
static int16_t y16(float y) { return (int16_t)iround(y * 16.0f); }
static void px_max(int32_t x, int32_t y, uint16_t c);
/* one piece of a stroke: the segment (ax, ay) .. (bx, by), in sixteenths of a pixel, about 1.7 px wide; each pixel lit
 * by how much of it the stroke covers (its centre's distance from the segment), brighter where strokes meet */
#define STROKE_HW16 14                   /* half the stroke's width, in sixteenths */
/* a segment hw16 sixteenths of a pixel either side of its line (ends rounded), lit over what is there (px_max) */
static void stroke_seg_w(int32_t ax, int32_t ay, int32_t bx, int32_t by, uint16_t c, int32_t hw16)
{
    int32_t x, y, m = (hw16 + 8) / 16 + 1, xa = ((ax < bx ? ax : bx) >> 4) - m + 1, xb = ((ax > bx ? ax : bx) >> 4) + m - 1;
    int32_t ya = ((ay < by ? ay : by) >> 4) - m, yb = ((ay > by ? ay : by) >> 4) + m;
    float dx = (float)(bx - ax), dy = (float)(by - ay), ll = dx * dx + dy * dy;
    for (x = xa - 1; x <= xb + 1; x++)
        for (y = ya; y <= yb; y++) {
            float px = (float)(x * 16 - ax), py = (float)(y * 16 - ay), t = ll > 0.0f ? (px * dx + py * dy) / ll : 0.0f, ex, ey, d;
            int32_t cov;
            t = fm_clampf(t, 0.0f, 1.0f);
            ex = px - t * dx;
            ey = py - t * dy;
            d = ex * ex + ey * ey;
            if (d >= (float)((hw16 + 8) * (hw16 + 8)))
                continue;                                       /* (clear of the stroke: no root taken) */
            d = fm_sqrtf(d);                                    /* sixteenths */
            cov = (int32_t)((float)(hw16 + 8) - d) * 16; /* 0 .. 256: full inside, a pixel's fade at the edge */
            if (cov <= 0)
                continue;
            px_max(x, y, cov >= 256 ? c : scale565(c, (uint32_t)cov));
        }
}
static void stroke_seg(int32_t ax, int32_t ay, int32_t bx, int32_t by, uint16_t c)
{
    stroke_seg_w(ax, ay, bx, by, c, STROKE_HW16);
}
/* a curve through ys[0..n-1] (rows in sixteenths of a pixel: y16), a point a column from x0, in the palette (column i
 * takes grad[gi + i]): smooth, one stroke wide, no halo; with fill_to >= 0, filled below it to that row, fading */
static void ui_curve(const int16_t *ys, int32_t n, int32_t x0, int32_t gi, int32_t fill_to)
{
    int32_t i, y;
    if (fill_to >= 0)
        for (i = 0; i < n; i++) {
            int32_t g = clamp(gi + i, 0, VW - 1), top = (ys[i] + 8) >> 4;
            for (y = top + 2; y < fill_to; y++)
                cv_pset(x0 + i, y, scale565(grad[g], (uint32_t)(70 * (fill_to - y) / (fill_to - top + 1))));
        }
    for (i = 1; i < n; i++)
        stroke_seg((x0 + i - 1) * 16, ys[i - 1], (x0 + i) * 16, ys[i], grad[clamp(gi + i, 0, VW - 1)]);
}

/* a pixel blended towards c by a/256 (over what is already on the canvas) */
static void px_blend(int32_t x, int32_t y, uint16_t c, uint32_t a)
{
    uint32_t o, r, g, bl;
    y += cv_oy;
    if (!a || (uint32_t)x >= cv_w || y < cv_y0 || y >= cv_y1)
        return;
    if (a >= 256u) {
        cv_px[(uint32_t)y * cv_w + (uint32_t)x] = swap16(c);
        return;
    }
    o = swap16(cv_px[(uint32_t)y * cv_w + (uint32_t)x]);
    r = (((c >> 11) & 31u) * a + ((o >> 11) & 31u) * (256u - a)) >> 8;
    g = (((c >> 5) & 63u) * a + ((o >> 5) & 63u) * (256u - a)) >> 8;
    bl = ((c & 31u) * a + (o & 31u) * (256u - a)) >> 8;
    cv_px[(uint32_t)y * cv_w + (uint32_t)x] = swap16(r << 11 | g << 5 | bl);
}
static uint16_t mix565c(uint16_t a, uint16_t b, uint32_t t)   /* a to b by t/256 */
{
    uint32_t r = (((a >> 11) & 31u) * (256u - t) + ((b >> 11) & 31u) * t) >> 8;
    uint32_t g = (((a >> 5) & 63u) * (256u - t) + ((b >> 5) & 63u) * t) >> 8;
    uint32_t bl = ((a & 31u) * (256u - t) + (b & 31u) * t) >> 8;
    return (uint16_t)(r << 11 | g << 5 | bl);
}
static uint32_t cov256(float c) { return c <= 0.0f ? 0u : c >= 1.0f ? 256u : (uint32_t)(c * 256.0f); }
/* a round disc of radius r centred on (x, y) (pixel centres at whole numbers), its edge anti-aliased */
static void aa_disc(float x, float y, float r, uint16_t c)
{
    int32_t px, py, x0 = (int32_t)fm_floorf(x - r - 1.0f), x1 = (int32_t)fm_floorf(x + r + 1.0f);
    int32_t y0 = (int32_t)fm_floorf(y - r - 1.0f), y1 = (int32_t)fm_floorf(y + r + 1.0f);
    for (py = y0; py <= y1; py++)
        for (px = x0; px <= x1; px++) {
            float dx = (float)px - x, dy = (float)py - y, d2 = dx * dx + dy * dy;
            if (d2 >= (r + 0.5f) * (r + 0.5f))
                continue;
            px_blend(px, py, c, cov256(r + 0.5f - fm_sqrtf(d2)));
        }
}
static void ui_dot(int32_t x, int32_t y, uint16_t ring, uint16_t core)   /* a puck: a 5 px disc, its ring, a halo */
{
    aa_disc((float)x, (float)y, 4.8f, scale565(ring, 70u));
    aa_disc((float)x, (float)y, 3.4f, ring);
    aa_disc((float)x, (float)y, 2.4f, core);
}

/* the angle of (x, y), -pi..pi (atan2; about 0.0001 rad off at most) */
static float ang2(float y, float x)
{
    float ax = fm_fabsf(x), ay = fm_fabsf(y), z, z2, a;
    if (ax < 1e-6f && ay < 1e-6f)
        return 0.0f;
    z = ax > ay ? ay / ax : ax / ay;
    z2 = z * z;
    a = z * (0.9998660f + z2 * (-0.3302995f + z2 * (0.1801410f + z2 * (-0.0851330f + z2 * 0.0208351f))));
    if (ay > ax)
        a = 1.57079633f - a;
    if (x < 0.0f)
        a = 3.14159265f - a;
    return y < 0.0f ? -a : a;
}
/* a knob, drawn for the FM-1's 240 px panel: a 270 degree track 4 px wide at radius 13, the part up to the value lit;
 * inside it a shaded cap (lighter at the top, a fine rim) with a white pointer at the value. Every edge is
 * anti-aliased: each pixel is worked out by its distance from the centre and its angle on the arc. */
#define KNOB_R 13.0f       /* the track's centre line */
#define KNOB_HW 2.0f       /* half its width */
#define KNOB_CAP 9.0f      /* the cap's radius */
#define C_CAP_T RGB(64, 72, 86)
#define C_CAP_B RGB(26, 30, 37)
#define C_CAP_RIM RGB(92, 102, 118)
static void ui_ring(int32_t cx, int32_t cy, float frac, int lit)
{
    const float A0 = 2.35619449f, SPAN = 4.71238898f, TWO_PI = 6.28318531f;
    float lt = fm_clampf(frac, 0.0f, 1.0f) * SPAN, pa = A0 + lt, ux = fm_cosf(pa), uy = fm_sinf(pa);
    uint16_t on = lit ? mix565c(C_CYAN, C_TXT, 110u) : C_CYAN;
    int32_t dx, dy, lim = (int32_t)(KNOB_R + KNOB_HW) + 1;
    for (dy = -lim; dy <= lim; dy++)
        for (dx = -lim; dx <= lim; dx++) {
            float d = fm_sqrtf((float)(dx * dx + dy * dy)), cr = KNOB_HW + 0.5f - fm_fabsf(d - KNOB_R), t, ca, m;
            if (d < KNOB_CAP + 0.5f) {                         /* the cap: shaded top to bottom, a rim, a pointer */
                float g = fm_clampf(((float)dy + KNOB_CAP) / (2.0f * KNOB_CAP), 0.0f, 1.0f), along, across, pc;
                uint16_t c = mix565c(C_CAP_T, C_CAP_B, cov256(g));
                float rim = 1.0f - fm_fabsf(d - (KNOB_CAP - 0.6f));
                if (rim > 0.0f)
                    c = mix565c(c, C_CAP_RIM, cov256(rim * (1.0f - g)));
                along = (float)dx * ux + (float)dy * uy;       /* the pointer: from 3 px out to the rim, 2 px wide */
                across = fm_fabsf((float)dx * uy - (float)dy * ux);
                pc = fm_minf(1.5f - across, fm_minf(along - 2.5f, KNOB_CAP - 0.8f - along) + 0.5f);
                if (pc > 0.0f)
                    c = mix565c(c, C_TXT, cov256(pc));
                px_blend(cx + dx, cy + dy, c, cov256(KNOB_CAP + 0.5f - d));
                continue;
            }
            if (cr <= 0.0f)
                continue;
            t = ang2((float)dy, (float)dx) - A0;
            while (t < 0.0f)
                t += TWO_PI;
            if (t <= SPAN)                                   /* on the arc: full, its two ends rounded off */
                ca = fm_minf(t, SPAN - t) * d + 0.5f;
            else                                             /* in the gap at the bottom: only the ends' fade */
                ca = 0.5f - fm_minf(t - SPAN, TWO_PI - t) * d;
            if (ca <= 0.0f)
                continue;
            m = fm_clampf((lt - t) * d + 0.5f, 0.0f, 1.0f);  /* lit up to the value, the boundary anti-aliased */
            if (frac <= 0.0f)
                m = 0.0f;
            px_blend(cx + dx, cy + dy, mix565c(C_TRACK, on, cov256(m)), cov256(fm_minf(cr, 1.0f) * fm_minf(ca, 1.0f)));
        }
}

/* ------------------------------------------------------------ live pictures --- */
/* Audio can interrupt UI. Read an entire generation or retain the last complete
 * one; never spin or disable audio interrupts. One recent onset survives a short
 * note between two display frames. The sample clock bounds its lifetime. */
static splfm_viz_t display_viz;
static uint32_t display_pulse;
static void take_display_viz(void)
{
    splfm_viz_t next;
    uint32_t before = viz_seq, pulse, at, now;
    if (before & 1u) return;
    RING_PUBLISH();
    splfm_viz_read(&syn, &next);
    pulse = viz_pulse_id; at = viz_pulse_at; now = scope_w;
    if (!next.on && pulse != display_pulse && now - at <= SR / 20u && viz_pulse.table == next.table)
        next = viz_pulse;
    RING_PUBLISH();
    if (before != viz_seq) return;
    display_viz = next;
    display_pulse = pulse;
}

/* a pixel lit to at least c, channel by channel (on the dark box: lines that cross add up to the brighter one) */
static void px_max(int32_t x, int32_t y, uint16_t c)
{
    uint32_t o, r, g, b;
    y += cv_oy;
    if ((uint32_t)x >= cv_w || y < cv_y0 || y >= cv_y1)
        return;
    o = swap16(cv_px[(uint32_t)y * cv_w + (uint32_t)x]);
    r = ((o >> 11) & 31u) > ((c >> 11) & 31u) ? (o >> 11) & 31u : (c >> 11) & 31u;
    g = ((o >> 5) & 63u) > ((c >> 5) & 63u) ? (o >> 5) & 63u : (c >> 5) & 63u;
    b = (o & 31u) > (c & 31u) ? o & 31u : c & 31u;
    cv_px[(uint32_t)y * cv_w + (uint32_t)x] = swap16(r << 11 | g << 5 | b);
}
/* an anti-aliased line (Wu's: each step lights the two pixels the line passes between, by how near it is to each),
 * from (x0, y0) to (x1, y1) in sixteenths of a pixel */
static void aa_line(int32_t x0, int32_t y0, int32_t x1, int32_t y1, uint16_t c)
{
    int32_t dx = x1 - x0, dy = y1 - y0, ax = dx < 0 ? -dx : dx, ay = dy < 0 ? -dy : dy, n, i;
    if (ax >= ay) {                      /* across: a step a pixel in x */
        if (dx < 0)
            n = x0, x0 = x1, x1 = n, n = y0, y0 = y1, y1 = n, dx = -dx, dy = -dy;
        n = (x1 >> 4) - (x0 >> 4);
        int32_t a = y0 * 256, step = n ? dy * 256 / n : 0;
        for (i = 0; i <= n; i++, a += step) {
            int32_t x = (x0 >> 4) + i, y = i == n ? y1 : a >> 8, f = y & 15;
            px_max(x, y >> 4, scale565(c, (uint32_t)(16 - f) * 16u));
            px_max(x, (y >> 4) + 1, scale565(c, (uint32_t)f * 16u));
        }
    } else {                             /* steep: a step a pixel in y */
        if (dy < 0)
            n = x0, x0 = x1, x1 = n, n = y0, y0 = y1, y1 = n, dx = -dx, dy = -dy;
        n = (y1 >> 4) - (y0 >> 4);
        int32_t a = x0 * 256, step = n ? dx * 256 / n : 0;
        for (i = 0; i <= n; i++, a += step) {
            int32_t y = (y0 >> 4) + i, x = i == n ? x1 : a >> 8, f = x & 15;
            px_max(x >> 4, y, scale565(c, (uint32_t)(16 - f) * 16u));
            px_max((x >> 4) + 1, y, scale565(c, (uint32_t)f * 16u));
        }
    }
}
/* the voice the screens follow: the newest note's, or (it has ended) the newest still sounding; -1 none */
static int32_t viz_voice(uint32_t on)
{
    uint32_t k, best = 0;
    int32_t v = -1;
    if (!on)
        return -1;
    if (display_viz.last < SPLFM_MAX_VOICES && (on >> display_viz.last & 1u))
        return (int32_t)display_viz.last;
    for (k = 0; k < SPLFM_MAX_VOICES; k++)
        if ((on >> k & 1u) && (v < 0 || (int32_t)(display_viz.voice[k].age - best) > 0))
            v = (int32_t)k, best = display_viz.voice[k].age;
    return v;
}
/* a playhead: a dotted line down the picture at x, and a dot on the line (the newest voice's); a small dot for each
 * other voice sounding */
static void ui_head(int32_t x, int32_t y, int32_t top, int32_t bot)
{
    int32_t j;
    for (j = top; j < bot; j += 2)
        px_max(x, j, scale565(C_CYAN, 110u));
    ui_dot(x, y, C_CYAN, C_TXT);
}
static void ui_pip(int32_t x, int32_t y)  /* another voice's place: a 3 px dot in a ring */
{
    aa_disc((float)x, (float)y, 2.3f, scale565(C_CYAN, 150u));
    aa_disc((float)x, (float)y, 1.5f, C_CYAN);
}

static void lib_tag(uint32_t p, char *t)   /* a library sound's "B1-03" (bank 1, sound 3) */
{
    t[0] = 'B';
    t[1] = (char)('1' + p / 16u % 8u);
    t[2] = '-';
    t[3] = (char)('0' + (p % 16u + 1u) / 10u);
    t[4] = (char)('0' + (p % 16u + 1u) % 10u);
    t[5] = 0;
}
static void preset_num(char *t)          /* "B1-03" (a library sound), "U1-03" (a user slot) */
{
    if (set.preset >= USER_BASE)
        user_tag(set.preset - USER_BASE, t);
    else
        lib_tag(set.preset, t);
}
static void preset_tag(char *t)          /* "B1-03 ACID LINE", "U1-03 REESE GROWL 2"; a sound the Lab sent: "LAB ACID SEQ" */
{
    char name[24];
    if (edit_name[0])
        t[0] = 0, text_cat(t, "LAB");
    else
        preset_num(t);
    text_cat(t, " ");
    upper(edit_name_now(), name);
    text_cat(t, name);
}

/* the header: the page tabs (or PLAY) and the preset, or a message for a moment */
static void draw_header(uint32_t now)
{
    char t[32];
    cv_begin(240, 20, C_BG);
    if (ui.save_mode) {                  /* the save screen: the slot and what is in it, for as long as it is open */
        char n[24];
        int32_t x;
        cv_rect(0, 0, 240, 20, C_LITBG);
        x = cv_text(8, 2, &FONT_B, "SAVE TO", C_TXT);
        user_tag(ui.save_slot, n);
        x = cv_text(x + 8, 2, &FONT_B, n, C_CYAN);
        if (user_used(ui.save_slot))
            upper(user_name[ui.save_slot], n);
        else
            n[0] = 0, text_cat(n, "EMPTY");
        cv_text(x + 8, 2, &FONT_B, n, user_used(ui.save_slot) ? C_TXT : C_LBL2);
    } else if (now < ui.msg_until) {
        int32_t x = cv_text(8, 2, &FONT_B, ui.msg[0], C_TXT);
        cv_text(x + 8, 2, &FONT_B, ui.msg[1], C_CYAN);
    } else if (pg.page == PG_PLAY) {
        int32_t w = text_w(&FONT_XS, "PLAY") + 10, x;
        cv_rect(8, 3, w, 14, C_CYAN);
        cv_text(13, 2, &FONT_XS, "PLAY", C_BG);
        t[0] = 0;
        {
            char n[8];
            preset_num(n);                /* "PRESET B1-03", "USER U1-03" */
            text_cat(t, set.preset >= USER_BASE ? "USER " : "PRESET ");
            text_cat(t, n);
        }
        x = 232 - text_w(&FONT_XS, t);
        cv_text(x, 2, &FONT_XS, t, C_LBL);
        if (FM1B_BLE)                    /* Bluetooth: lit while a computer or a device is connected */
            cv_text(x - 8 - text_w(&FONT_XS, "BLE"), 2, &FONT_XS, "BLE",
                    plat_ble_connected() || (FM1B_BLE_CENTRAL && plat_ble_device() == BLE_DEV_READY) ? C_CYAN : C_TRACK);
    } else {
        uint32_t i;
        int32_t x = 6;
        for (i = PG_OSC; i < PG_VOICE; i++) {
            int on = i == page_parent(pg.page);
            const char *tab = on ? PAGES[pg.page].tab : PAGES[i].tab;   /* (a second page in its first's tab) */
            int32_t w = text_w(&FONT_XS, tab) + 8;
            if (on)
                cv_rect(x, 3, w, 14, C_CYAN);
            cv_text(x + 4, 2, &FONT_XS, tab, on ? C_BG : C_LBL);
            x += w + 1;
        }
        preset_tag(t);
        if (232 - text_w(&FONT_XS, t) < x + 6)   /* (a long tab: the preset's number alone, "09") */
            t[2] = 0;
        cv_text(232 - text_w(&FONT_XS, t), 2, &FONT_XS, t, C_LBL);
    }
    cv_blit(0, 0);
}

/* ---- the pages' displays (a 224 x 98 box at (8, 2) of a 240 x 102 strip) ---- */
#define DX 8
#define DY 2
#define DH 98

/* OSC, laid out as the Lab's screen draws it, on the FM-1's own pixels: 8 frames of the bank behind, sine end to saw
 * end, each 170 px wide (a point every 2 px), stepped 4 px right and 3 px up from one to the next, so every frame
 * starts on a whole pixel, and tinted in the palette
 * and tinted in the palette; in front, large, the frame WT POS picks, warped as the engine warps it.
 * While a note sounds it moves with the sound, as wavetable synths draw the oscillator's play position: the front
 * frame is the newest voice's WT POS as it plays (after the LFO and the matrix), its height rises and falls with that
 * voice's amp envelope, the back frame nearest it lights up, and a tick under the picture marks each voice's place
 * in the table (POLY: one a note). The back frames are worked out once a table (only the front one moves), and the
 * front frame's peak once a place; at the right, the output's level */
#define OSC_BACK_N 85                    /* a back frame's segments: 2 px each */
static struct {
    int32_t table;                       /* the table the back frames are of (-2: none yet) */
    int16_t y[8][OSC_BACK_N + 1];        /* their points' rows, in sixteenths */
    int32_t pk_fi, pk_ff, pk_mip;                /* the front frame's place its peak is of, and the peak's inverse */
    float pk;
} oc = {-2, {{0}}, -1, -1, -1, 1.0f};
static float osc_pos(int32_t v)   /* the place in the table shown: as it plays, or the knob's */
{
    return v >= 0 ? display_viz.voice[v].wt : pg.p[SPLFM_WT_POS];
}
static void osc_meter(void)              /* the output's peak, -48..0 dB, and its last peak held a second */
{
    uint32_t w = scope_w, i, pk = 0;
    int32_t h, hp, x = DX + VW - 7, top = DY + 20, bot = DY + 92;
    uint32_t now = plat_ms();
    static uint32_t at;
    float db;
    uint32_t dt = now - at;
    if (dt > 100u)                     /* reset stale meter after page/background gap */
        pg.lvl = pg.lvl_pk = -60.0f, pg.pk_at = now;
    at = now;
    for (i = 1; i <= 1470u; i++) {       /* the last 33 ms (a frame's worth: nothing between two frames is missed) */
        int32_t v = scope_ring[(w - i) & (SCOPE_N - 1u)];
        uint32_t a = (uint32_t)(v < 0 ? -v : v);
        if (a > pk)
            pk = a;
    }
    db = pk ? 6.0206f * fm_log2f((float)pk / 32767.0f) : -60.0f;
    if (db >= pg.lvl)                    /* up at once, down 24 dB a second (frames are 33 ms apart, or more) */
        pg.lvl = db;
    else
        pg.lvl = fm_clampf(pg.lvl - 0.024f * (float)dt, db, 0.0f);
    if (pg.lvl >= pg.lvl_pk || now - pg.pk_at > 1000u)
        pg.lvl_pk = pg.lvl, pg.pk_at = now;
    cv_rect(x, top, 3, bot - top, C_TRACK);
    h = (int32_t)((fm_clampf(pg.lvl, -48.0f, 0.0f) + 48.0f) * (float)(bot - top) / 48.0f);
    hp = (int32_t)((fm_clampf(pg.lvl_pk, -48.0f, 0.0f) + 48.0f) * (float)(bot - top) / 48.0f);
    for (i = 0; i < (uint32_t)h; i++)    /* the palette, low to high, up the bar; the top 6 dB hot */
        cv_rect(x, bot - 1 - (int32_t)i, 3, 1, (int32_t)i > (bot - top) * 42 / 48 ? C_TXT : grad[i * (VW - 1u) / (uint32_t)(bot - top)]);
    if (hp > 1)
        cv_rect(x - 1, bot - hp, 5, 1, C_TXT);
}
static int osc_live(void) { return pg.lvl > -48.0f || pg.lvl_pk > -48.0f; }   /* the meter still has a level to fall */
static void disp_osc(void)
{
    static int16_t ys[187];
    uint32_t on = display_viz.table == (uint32_t)syn.table_built ? display_viz.on : 0u;
    int32_t v = viz_voice(on), i, k;
    float wtp = osc_pos(v) * (float)(SPLFM_WT_FRAMES - 1u), ff, amp = 1.0f, lit = wtp * 7.0f / 31.0f;
    int32_t fi = (int32_t)wtp;
    if (fi > (int32_t)SPLFM_WT_FRAMES - 2)
        fi = (int32_t)SPLFM_WT_FRAMES - 2;
    ff = wtp - (float)fi;
    if (oc.table != syn.table_built) {   /* a new table: its back frames' points */
        oc.table = syn.table_built;
        oc.pk_fi = -1;
        for (k = 0; k < 8; k++) {
            const splfm_wt_t *t = wt + (uint32_t)((k * 31 + 3) / 7) * (SPLFM_WT_SIZE + 1u);
            for (i = 0; i <= OSC_BACK_N; i++)
                oc.y[k][i] = (int16_t)((DY + 16 + 52 - 3 * k) * 16 - t[(uint32_t)i * SPLFM_WT_SIZE / OSC_BACK_N] * (23 * 16) / 32767);
        }
    }
    for (k = 7; k >= 0; k--) {           /* the bank behind, the farthest first; the one nearest the place lit */
        float d = lit - (float)k;
        uint32_t f = 104u;
        int32_t px = 0, py = 0;
        if (v >= 0) {                    /* (playing: the others dimmer, the nearest up to full) */
            d = d < 0.0f ? -d : d;
            f = d < 1.0f ? 72u + (uint32_t)((1.0f - d) * 183.0f) : 72u;
        }
        for (i = 0; i <= OSC_BACK_N; i++) {
            int32_t x = (DX + 15 + 4 * k + 2 * i) * 16;
            if (i)
                aa_line(px, py, x, oc.y[k][i], scale565(grad[clamp((x >> 4) - DX, 0, VW - 1)], f));
            px = x, py = oc.y[k][i];
        }
    }
    if (v >= 0)                          /* the sound's level: the front frame breathes with it */
        amp = 0.3f + 0.7f * fm_clampf(display_viz.voice[v].env, 0.0f, 1.0f);
    {                                    /* the frame at that place, in front, at its own peak */
        int32_t mip = v >= 0 ? display_viz.voice[v].mip : 0;
        const splfm_wt_t *a = wt + ((uint32_t)mip * SPLFM_WT_FRAMES + (uint32_t)fi) * (SPLFM_WT_SIZE + 1u), *b = a + (SPLFM_WT_SIZE + 1u);
        int32_t wm = v >= 0 ? display_viz.voice[v].warp : clamp(iround(pg.p[SPLFM_WARP]), 0, 3), fq = (int32_t)(ff * 64.0f);
        float wa = pg.p[SPLFM_WARP_AMT], wk = v >= 0 ? display_viz.voice[v].wk : (wm == 3 ? 1.0f / (1.0f + wa * 7.0f) : 1.0f + wa * 7.0f);
        if (fi != oc.pk_fi || fq != oc.pk_ff || mip != oc.pk_mip) {   /* its peak over every sample (a sample of them misses peaks) */
            float pk = 0.0f, f2 = (float)fq / 64.0f;
            for (i = 0; i < (int32_t)SPLFM_WT_SIZE; i++) {
                uint32_t q = (uint32_t)i;
                float x = ((float)a[q] + ((float)b[q] - (float)a[q]) * f2) * (1.0f / 32767.0f);
                if (x < 0.0f)
                    x = -x;
                if (x > pk)
                    pk = x;
            }
            oc.pk = pk > 0.001f ? 1.0f / pk : 1.0f;
            oc.pk_fi = fi, oc.pk_ff = fq, oc.pk_mip = mip;
        }
        for (i = 0; i < 187; i++) {
            float ph = (float)i / 187.0f;
            uint32_t q;
            float x;
            if (wm == 1) {               /* the warp, as the engine's (sync, bend) */
                ph *= wk;
                ph -= (float)(int32_t)ph;
            } else if (wm) {
                ph = ph / (ph + (1.0f - ph) * wk);
            }
            {
                float smp = ph * (float)SPLFM_WT_SIZE, t = smp - (float)(uint32_t)smp;
                q = (uint32_t)smp & (SPLFM_WT_SIZE - 1u);
                float z0 = (float)a[q] + ((float)b[q] - (float)a[q]) * ff;
                float z1 = (float)a[q+1u] + ((float)b[q+1u] - (float)a[q+1u]) * ff;
                x = (z0 + (z1-z0)*t) * (1.0f / 32767.0f) * oc.pk * amp;
            }
            ys[i] = (int16_t)((float)((DY + 16 + 47) * 16) - x * (26.0f * 16.0f));
        }
        for (i = 1; i < 187; i++) {
            int32_t x = (DX + 15 + i) * 16;
            uint16_t c = grad[clamp(15+i,0,VW-1)];
            stroke_seg(x - 16, ys[i - 1], x, ys[i], c);
        }
    }
    if (v >= 0)                          /* each voice's place in the table, under the picture (the newest white) */
        for (k = 0; k < (int32_t)SPLFM_MAX_VOICES; k++)
            if (on >> k & 1u) {
                int32_t x = DX + 15 + (int32_t)(fm_clampf(display_viz.voice[k].wt, 0.0f, 1.0f) * 186.0f);
                cv_rect(x - 1, DY + 92, 3, 3, k == v ? C_TXT : C_CYAN);
            }
    osc_meter();
    pg.viz_shown = v >= 0;
}

/* FM: the carrier B, phase-modulated by A, over 2.5 cycles; A dashed under it. While a note sounds the FM index is
 * the newest voice's as it plays (OP ENV and the matrix bend the curve), and a playhead runs along the carrier: the
 * sound's own cycle is far too fast to watch, so it runs at the note's pitch / 256 (A4: 1.7 passes a second; a higher
 * note, faster) */
static void disp_fm(void)
{
    static int16_t ys[200];
    static const float RATIOS[10] = {0.5f, 1, 1.5f, 2, 3, 4, 5, 6, 7, 8};
    uint32_t on = display_viz.on;
    int32_t v = viz_voice(on), i;
    float ratio = RATIOS[clamp((int32_t)(pg.p[SPLFM_RATIO] + 0.5f), 0, 9)];
    float idx = (v >= 0 ? display_viz.voice[v].index : pg.p[SPLFM_FM_AMOUNT] * 3.2f) * 0.16f * 6.2831853f;
    float fb = v >= 0 ? display_viz.voice[v].fb : pg.p[SPLFM_FM_FEEDBACK] * 1.2f, prev = 0.0f;
    for (i = 0; i < 200; i++) {
        float t = (float)i / 200.0f * 2.5f;
        float mod = fm_sinf(6.2831853f * ratio * t + fb * prev);
        prev = mod;
        if (i % 4 < 2)                   /* the modulator, dashed */
            cv_pset(DX + 12 + i, DY + 58 - (int32_t)(mod * 12.0f), C_BACK);
        ys[i] = y16((float)(DY + 58) - fm_sinf(6.2831853f * t + idx * mod) * 26.0f);
    }
    ui_curve(ys, 200, DX + 12, 12, -1);
    if (v >= 0) {
        i = clamp((int32_t)(display_viz.voice[v].guide * 199.0f), 0, 199);
        ui_head(DX + 12 + i, (ys[i] + 8) >> 4, DY + 18, DY + 94);
        cv_text(DX + 12, DY + 84, &FONT_XS, "PHASE /256", C_LBL2);
    }
    pg.viz_shown = v >= 0;
}

/* where an ADSR drawn as env_curve's is at level e in stage st (1 attack, 2 decay/sustain, 3 release): the time on the
 * picture's axis (attack linear; decay and release as the engine's, exp(-4 t / time); held at the sustain's start) */
static float env_time(float a, float d, float s, float r, float hold, float e, int32_t st)
{
    float tail = s + (1.0f - s) * fm_expf(-4.0f), t;
    if (st == 1)
        return fm_clampf(e, 0.0f, 1.0f) * a;
    if (st == 2) {
        if (e - s <= 1e-4f || 1.0f - s <= 1e-4f)
            return a + d;
        t = a - d * 0.25f * fm_logf((e - s) / (1.0f - s));
        return fm_clampf(t, a, a + d);
    }
    if (e >= tail)
        return a + d + hold;
    t = a + d + hold - r * 0.25f * fm_logf((e > 1e-6f ? e : 1e-6f) / tail);
    return fm_clampf(t, a + d + hold, a + d + hold + r);
}
/* an ADSR, flipped for a negative amount; while notes sound, each voice's place on it (menv: the MOD ENV's, else the
 * amp envelope's): the newest voice's playhead, a dot for each other */
static void env_curve(float a, float d, float s, float r, int flip, int menv)
{
    static int16_t ys[200];
    float hold = 0.6f, tot = a + d + hold + r, top = (float)(DY + 20), base = (float)(DY + 88), h = base - top;
    uint32_t on = display_viz.on, k;
    int32_t i, nv = viz_voice(on);
    for (i = 0; i < 200; i++) {
        float t = (float)i / 199.0f * tot, v;
        if (t < a)
            v = t / a;
        else if (t < a + d)
            v = s + (1.0f - s) * fm_expf(-4.0f * (t - a) / d);
        else if (t < a + d + hold)
            v = s + (1.0f - s) * fm_expf(-4.0f);
        else
            v = (s + (1.0f - s) * fm_expf(-4.0f)) * fm_expf(-4.0f * (t - a - d - hold) / r);
        ys[i] = y16(flip ? top + v * h : base - v * h);
    }
    for (i = 0; i < 3; i++) {            /* the stages' edges */
        float te = i == 0 ? a : i == 1 ? a + d : a + d + hold;
        int32_t x = DX + 12 + (int32_t)(te / tot * 199.0f), y;
        for (y = (int32_t)top; y < (int32_t)base; y += 3)
            cv_pset(x, y, C_TRACK);
    }
    ui_curve(ys, 200, DX + 12, 12, (int32_t)(flip ? top : base));
    if (nv >= 0)
        for (k = 0; k < SPLFM_MAX_VOICES; k++) {
            uint32_t vi = (k + (uint32_t)nv + 1u) % SPLFM_MAX_VOICES;
            float e = menv ? display_viz.voice[vi].menv : display_viz.voice[vi].env, t;
            int32_t stage = display_viz.voice[vi].stage;
            int32_t st = menv ? (stage == 0 || stage == 3 ? 3 : display_viz.voice[vi].mstage) : stage, x, y;
            if (!(on >> vi & 1u) || st < 1 || st > 3)
                continue;
            e = fm_clampf(e, 0.0f, 1.0f);
            t = env_time(a, d, s, r, hold, e, st);
            x = DX + 12 + clamp((int32_t)(t / tot * 199.0f), 0, 199);
            y = iround(flip ? top + e * h : base - e * h);
            if ((int32_t)vi == nv)
                ui_head(x, y, (int32_t)top, (int32_t)base);
            else
                ui_pip(x, y);
        }
    pg.viz_shown = nv >= 0;
}
static void disp_env(void)
{
    env_curve(pg.p[SPLFM_ATTACK], pg.p[SPLFM_DECAY], pg.p[SPLFM_SUSTAIN], pg.p[SPLFM_RELEASE], 0, 0);
}
/* MOD ENV: its curve (upside down for a negative amount), and where it goes */
static void disp_menv(void)
{
    float amt = pg.p[SPLFM_MENV_AMT];
    char t[32], v[12];
    env_curve(pg.p[SPLFM_MENV_ATTACK], pg.p[SPLFM_MENV_DECAY], pg.p[SPLFM_MENV_SUSTAIN], pg.p[SPLFM_MENV_RELEASE],
              amt < 0.0f, 1);
    t[0] = 0;
    if (amt == 0.0f) {
        text_cat(t, "OFF: TURN ALGO");
    } else {
        text_cat(t, "> ");
        p_text(SPLFM_MENV_DEST, pg.p[SPLFM_MENV_DEST], v);
        text_cat(t, v);
        text_cat(t, " ");
        p_text(SPLFM_MENV_AMT, amt, v);
        text_cat(t, v);
    }
    cv_text(DX + VW - 8 - text_w(&FONT_XS, t), amt < 0.0f ? DY + 78 : DY + 19, &FONT_XS, t, amt == 0.0f ? C_LBL2 : C_CYAN);
}
/* MATRIX: the 8 slots, 2 x 4: source > target, and the amount as a bar from the middle (the slot on the knobs framed) */
static void disp_matrix(void)
{
    static const char *const SRC[SPLFM_NMSRC] = {"--", "ENV", "LFO1", "LFO2"};
    uint32_t k;
    for (k = 0; k < SPLFM_MOD_SLOTS; k++) {
        int32_t x = DX + 4 + (int32_t)(k / 4u) * 110, y = DY + 18 + (int32_t)(k % 4u) * 20, cx = x + 53, bw;
        int32_t src = clamp(iround(pg.p[SPLFM_MOD_SRC(k)]), 0, (int32_t)SPLFM_NMSRC - 1);
        float amt = pg.p[SPLFM_MOD_AMT(k)];
        int on = src > 0 && amt != 0.0f;
        char t[24], n[4];
        if (k == pg.slot)
            frame_rect(x, y, 106, 19, C_LITBG, C_CYAN);
        n[0] = (char)('1' + k), n[1] = 0;
        cv_text(x + 3, y + 1, &FONT_XS, n, k == pg.slot ? C_CYAN : C_LBL2);
        t[0] = 0;
        text_cat(t, SRC[src]);
        if (src > 0) {
            text_cat(t, ">");
            text_cat(t, SPLFM_MT_NAMES[clamp(iround(pg.p[SPLFM_MOD_DEST(k)]), 0, (int32_t)SPLFM_NMT - 1)]);
        }
        cv_text(x + 14, y + 1, &FONT_XS, t, on ? C_TXT : C_LBL2);
        cv_rect(x + 14, y + 16, 88, 1, C_TRACK);   /* the amount: -100 % at the left, +100 % at the right */
        cx = x + 58;
        bw = (int32_t)(fm_fabsf(amt) * 44.0f + 0.5f);
        if (on && bw > 0)
            cv_rect(amt < 0.0f ? cx - bw : cx, y + 15, bw, 3, C_CYAN);
        cv_rect(cx, y + 14, 1, 4, C_LBL2);
    }
}

static void sync_note(uint32_t sync_id);
/* GLOBAL: the tempo, large, and a bar of 16ths as the swing places them (the off-beats pushed back) */
static void disp_global(void)
{
    char t[16];
    float sw = pg.p[SPLFM_SWING], m = 0.5f + sw / 3.0f;
    uint32_t i;
    if (ck_ext) {                        /* following a MIDI clock: its tempo, to a tenth */
        int32_t b10 = iround(syn.p[SPLFM_BPM] * 10.0f);
        char v[4];
        int_text(b10 / 10, t);
        text_cat(t, ".");
        int_text(b10 % 10, v);
        text_cat(t, v);
    } else
        int_text(iround(pg.p[SPLFM_BPM]), t);
    cv_text(DX + 14, DY + 22, &FONT_B, t, C_TXT);
    cv_text(DX + 16 + text_w(&FONT_B, t), DY + 26, &FONT_XS, "BPM", C_LBL);
    {                                    /* the clock: whose it is */
        const char *c = ck_ext ? "MIDI CLOCK IN" : set.sync == 1u ? "SENDING MIDI CLOCK" : set.sync == 2u ? "OWN  (FOLLOWS MIDI CLOCK)" : "OWN";
        cv_text(DX + VW - 8 - text_w(&FONT_XS, c), DY + 26, &FONT_XS, c, ck_ext || set.sync == 1u ? C_CYAN : C_LBL2);
    }
    for (i = 0; i < 16u; i++) {          /* a bar: 16 16ths; each 8th's second one at m of the way */
        float x = ((float)(i / 2u) + (i & 1u ? m : 0.0f)) / 8.0f;
        int32_t px = DX + 14 + (int32_t)(x * 190.0f), h = i % 4u == 0u ? 14 : 8;
        cv_rect(px, DY + 74 - h, 3, h, i & 1u ? C_CYAN : C_TXT);
    }
    cv_rect(DX + 14, DY + 75, 193, 1, C_TRACK);
    {
        char v[12];
        t[0] = 0;
        text_cat(t, "SWING ");
        p_text(SPLFM_SWING, sw, v);
        text_cat(t, v);
        cv_text(DX + VW - 8 - text_w(&FONT_XS, t), DY + 82, &FONT_XS, t, sw > 0.0f ? C_CYAN : C_LBL2);
    }
}
/* ARP: its order over a chord (C, E, G) and its octaves, as steps from low to high; the state, and how to change it */
/* BANKS: the library's 8 banks and the user's 8 (a user bank with no sounds: dim), the bank in use lit; under them
 * that bank's name and how many sounds it holds, and the sound playing. PRESET picks the bank (bank_step, app.c) */
static uint32_t bank_of(uint32_t p);
static uint32_t bank_sounds(uint32_t b, uint32_t *out);
static void disp_banks(void)
{
    uint32_t cur = bank_of(set.preset), b, order[16], n;
    char t[40], v[8];
    for (b = 0; b < LIB_BANKS + NBANKS; b++) {
        int32_t x = DX + 6 + (int32_t)(b % 8u) * 27, y = DY + 22 + (int32_t)(b / 8u) * 24;
        uint32_t has = bank_sounds(b, order) > 0;
        t[0] = b < LIB_BANKS ? 'B' : 'U', t[1] = (char)('1' + b % 8u), t[2] = 0;
        cv_rect(x, y, 24, 19, b == cur ? C_LITBG : C_CHIP);
        cv_rect(x, y, 24, 1, b == cur ? C_CYAN : C_CHIPBD);
        cv_text(x + 12 - text_w(&FONT_XS, t) / 2, y + 5, &FONT_XS, t, b == cur ? C_CYAN : has ? C_TXT : C_TRACK);
    }
    n = bank_sounds(cur, order);
    t[0] = cur < LIB_BANKS ? 'B' : 'U', t[1] = (char)('1' + cur % 8u), t[2] = ' ', t[3] = 0;
    text_cat(t, cur < LIB_BANKS ? LIB_TITLE[cur] : "USER");
    text_cat(t, "  ");
    int_text((int32_t)n, v);
    text_cat(t, v);
    text_cat(t, n == 1u ? " SOUND" : " SOUNDS");
    cv_text(DX + 6, DY + 74, &FONT_XS, t, C_TXT);
    preset_tag(t);
    cv_text(DX + 6, DY + 86, &FONT_XS, t, C_CYAN);
}
static void disp_arp(void)
{
    static const char *const AS[3] = {"OFF  (PRESS ARP)", "ON", "LATCH"};
    uint32_t octs = (uint32_t)clamp(iround(pg.p[SPLFM_ARP_OCT]), 1, 4), len = 3u * octs, i;
    int32_t mode = iround(pg.p[SPLFM_ARP_MODE]);
    for (i = 0; i < 16u; i++) {
        uint32_t idx, h;
        if (mode == 1)
            idx = len - 1u - i % len;
        else if (mode == 2)
            idx = len == 1u ? 0 : (i % (2u * len - 2u) < len ? i % (2u * len - 2u) : 2u * len - 2u - i % (2u * len - 2u));
        else if (mode == 3)
            idx = (i * 7u + 3u) % len;   /* (random: a sample of it) */
        else
            idx = i % len;
        h = 6u + idx * 50u / (len > 1u ? len - 1u : 1u);
        cv_rect(DX + 14 + (int32_t)i * 12, DY + 74 - (int32_t)h, (int32_t)(1.0f + pg.p[SPLFM_ARP_GATE] * 9.0f), (int32_t)h,
                ui.arp ? C_CYAN : C_LBL2);   /* (each step as wide as its gate) */
    }
    cv_rect(DX + 14, DY + 75, 190, 1, C_TRACK);
    cv_text(DX + 14, DY + 82, &FONT_XS, AS[ui.arp % 3u], ui.arp ? C_CYAN : C_LBL2);
}
/* SEQ: the pattern's steps as bars by pitch (an accent bright, a rest a dash, past the length dim), the playhead and the
 * step on the knobs (step entry: the next to fill); the state below */
static void disp_seq(void)
{
    int32_t lo = 127, hi = 0, play = ui.seq_play ? syn.sq.shown : -1, i;
    uint32_t cur = pg.seq_cur % set.seq_len;
    for (i = 0; i < (int32_t)SPLFM_STEPS; i++)
        if (set.seq_note[i] >= 0) {
            lo = set.seq_note[i] < lo ? set.seq_note[i] : lo;
            hi = set.seq_note[i] > hi ? set.seq_note[i] : hi;
        }
    for (i = 0; i < (int32_t)SPLFM_STEPS; i++) {
        int32_t x = DX + 14 + i * 12, n = set.seq_note[i], in = i < (int32_t)set.seq_len;
        uint16_t c = !in ? C_TRACK : set.seq_acc >> i & 1u ? C_CYAN : C_TXT;
        if (i == play)
            cv_rect(x - 1, DY + 20, 12, 56, C_LITBG);
        if (n >= 0) {
            int32_t h = 6 + (hi > lo ? (n - lo) * 44 / (hi - lo) : 22);
            cv_rect(x, DY + 74 - h, 10, h, c);
        } else {
            cv_rect(x + 2, DY + 72, 6, 2, in ? C_LBL2 : C_TRACK);
        }
        if (i == (int32_t)cur)           /* the step on the knobs */
            cv_rect(x, DY + 78, 10, 2, ui.seq_rec ? C_CYAN : C_TXT);
    }
    cv_rect(DX + 14, DY + 75, 190, 1, C_TRACK);
    cv_text(DX + 14, DY + 82, &FONT_XS, ui.seq_rec ? "REC  STEP ENTRY" : ui.seq_play ? "PLAYING" : "STOPPED  (PRESS PLAY)",
            ui.seq_rec || ui.seq_play ? C_CYAN : C_LBL2);
}
/* SPACE: the reverb's tail to scale (its height the mix, its length the size), the chorus's sway on it, OTT's three
 * bands' gains live (up: above the line), and the delay's note value when synced */
static void disp_space(void)
{
    static int16_t ys[200];
    float mix = pg.p[SPLFM_REVERB_MIX], size = pg.p[SPLFM_REVERB_SIZE], ch = pg.p[SPLFM_CHORUS_MIX];
    /* RT60 from the tank: a round trip ~0.72 s loses decay^2, so 60 dB takes 0.72 * 3 / -log10(decay^2); drawn in dB,
     * a straight fall from the mix to silence, the box 8 s wide */
    float decay = 0.25f + 0.62f * size, rt = 2.16f / (-2.0f * 0.30103f * fm_log2f(decay));
    uint32_t i;
    for (i = 0; i < 200u; i++) {
        float t = (float)i / 149.0f * 8.0f, v = t < rt ? mix * (1.0f - t / rt) : 0.0f;
        v *= 1.0f + 0.25f * ch * fm_sinf((float)i * 0.25f);
        ys[i] = y16((float)(DY + 76) - v * 50.0f);
    }
    if (mix > 0.0f)
        ui_curve(ys, 150, DX + 12, 12, DY + 76);
    cv_rect(DX + 12, DY + 77, 150, 1, C_TRACK);
    for (i = 0; i < 3u; i++) {           /* OTT: low, mid, high; the gain up from the line, or down */
        float g = pg.p[SPLFM_OTT] > 0.0f ? syn.ott_g[i] : 1.0f;
        int32_t h = (int32_t)(fm_log2f(g > 0.01f ? g : 0.01f) * 12.0f), x = DX + 176 + (int32_t)i * 14;
        h = clamp(h, -26, 26);
        cv_rect(x, DY + 50, 10, 1, C_TRACK);
        if (h > 0)
            cv_rect(x, DY + 50 - h, 10, h, C_CYAN);
        else if (h < 0)
            cv_rect(x, DY + 51, 10, -h, C_LBL2);
    }
    cv_text(DX + 174, DY + 80, &FONT_XS, "OTT", pg.p[SPLFM_OTT] > 0.0f ? C_CYAN : C_LBL2);
    sync_note(SPLFM_DELAY_SYNC);
}

static float lfo_at(uint32_t shape, float ph)   /* the processor's lfo() */
{
    switch (shape) {
    case 1: return ph < 0.5f ? ph * 4.0f - 1.0f : 3.0f - ph * 4.0f;
    case 2: return ph < 0.5f ? 1.0f : -1.0f;
    case 3: {                            /* S+H: steps (a fixed pattern, for the picture) */
        static const float SH[8] = {0.6f, -0.3f, 0.9f, -0.8f, 0.1f, 0.7f, -0.6f, -0.1f};
        return SH[(uint32_t)(ph * 8.0f) & 7u];
    }
    default: return fm_sinf(6.2831853f * ph);
    }
}
/* the tempo a synced LFO follows, bottom left: "1/8 AT 120 BPM" */
static void sync_note(uint32_t sync_id)
{
    char t[32], v[12];
    int32_t k = iround(pg.p[sync_id]);
    if (k <= 0)
        return;
    t[0] = 0;
    text_cat(t, SPLFM_SYNC_NAMES[clamp(k, 0, (int32_t)SPLFM_NSYNC - 1)]);
    text_cat(t, " AT ");
    p_text(SPLFM_BPM, pg.p[SPLFM_BPM], v);
    text_cat(t, v);
    cv_text(DX + 8, DY + 84, &FONT_XS, t, C_CYAN);
}
/* the shape, two cycles, and a playhead where it is now (the audio's state, read only); retrig: LFO 2 a note, its
 * playhead the newest voice's and a dot for each other voice sounding */
static void lfo_draw(uint32_t shape_id, float phase, float rate, float actual, int retrig)
{
    static int16_t ys[200];
    uint32_t shape = (uint32_t)clamp((int32_t)(pg.p[shape_id] + 0.5f), 0, 3), on = display_viz.on, k;
    int32_t i, x, nv = viz_voice(on);
    for (i = 0; i < 200; i++) {
        float p = (float)i / 100.0f;
        p -= (float)(int32_t)p;
        ys[i] = y16((float)(DY + 54) - lfo_at(shape, shape == 3 ? (float)i / 200.0f : p) * 24.0f);
    }
    ui_curve(ys, 200, DX + 12, 12, -1);
    if (retrig && nv >= 0)
        for (k = 0; k < SPLFM_MAX_VOICES; k++)
            if ((on >> k & 1u) && (int32_t)k != nv) {
                x = rate > 12.0f ? 99 : clamp((int32_t)(display_viz.voice[k].l2 * 100.0f), 0, 199);
                ui_pip(DX + 12 + x, iround((float)(DY + 54) - display_viz.voice[k].l2_value * 24.0f));
            }
    /* On a 30 Hz LCD, fast phase motion aliases. Show the actual modulation
     * value at a fixed marker instead of a falsely reversed playhead. */
    x = rate > 12.0f ? 99 : clamp((int32_t)(phase * 100.0f), 0, 199);
    ui_head(DX + 12 + x, iround((float)(DY + 54) - actual * 24.0f), DY + 20, DY + 82);
    if (rate > 12.0f) cv_text(DX + 12, DY + 18, &FONT_XS, "FAST: LEVEL", C_LBL2);
}
static void disp_lfo(void)
{
    lfo_draw(SPLFM_LFO_SHAPE, display_viz.lfo1, display_viz.lfo1_rate, display_viz.lfo1_value, 0);
    sync_note(SPLFM_LFO_SYNC);
}
/* LFO 2: its shape and where it is (FREE: the shared one; RETRIG: the latest note's), its tempo, and its route */
static void disp_lfo2(void)
{
    float amt = pg.p[SPLFM_LFO2_AMT];
    char t[32], v[12];
    int free = iround(pg.p[SPLFM_LFO2_MODE]), nv = viz_voice(display_viz.on);
    uint32_t vi = nv >= 0 ? (uint32_t)nv : display_viz.last % SPLFM_MAX_VOICES;
    lfo_draw(SPLFM_LFO2_SHAPE, free ? display_viz.lfo2 : display_viz.voice[vi].l2,
             display_viz.lfo2_rate, free ? display_viz.lfo2_value : display_viz.voice[vi].l2_value, !free);
    sync_note(SPLFM_LFO2_SYNC);
    t[0] = 0;
    if (amt == 0.0f) {
        text_cat(t, "OFF: TURN ALGO");
    } else {
        text_cat(t, "> ");
        p_text(SPLFM_LFO2_DEST, pg.p[SPLFM_LFO2_DEST], v);
        text_cat(t, v);
        text_cat(t, " ");
        p_text(SPLFM_LFO2_AMT, amt, v);
        text_cat(t, v);
    }
    cv_text(DX + VW - 8 - text_w(&FONT_XS, t), DY + 84, &FONT_XS, t, amt == 0.0f ? C_LBL2 : C_CYAN);
}

static void disp_fx(void)
{
    static int16_t ys[108];
    int32_t i, px, py;
    float fc = pg.p[SPLFM_CUTOFF], k = 2.0f - 1.9f * pg.p[SPLFM_RES];
    /* the X/Y pad: drive across, delay mix up */
    frame_rect(DX + 6, DY + 16, 92, 78, RGB(11, 13, 16), C_CHIPBD);
    for (i = 1; i < 4; i++) {
        cv_rect(DX + 6 + i * 23, DY + 17, 1, 76, C_GRID);
        cv_rect(DX + 7, DY + 16 + i * 19, 90, 1, C_GRID);
    }
    px = DX + 6 + (int32_t)(pg.p[SPLFM_DRIVE] * 91.0f);
    py = DY + 93 - (int32_t)(pg.p[SPLFM_MIX] * 76.0f);
    cv_rect(px, DY + 17, 1, 76, RGB(31, 76, 87));
    cv_rect(DX + 7, py, 90, 1, RGB(31, 76, 87));
    for (i = 2; i >= 0; i--)
        ui_dot(DX + 6 + (int32_t)(pg.trail[i][0] * 91.0f), DY + 93 - (int32_t)(pg.trail[i][1] * 76.0f), scale565(C_CYAN, 90u),
            scale565(C_CYAN, 120u));
    ui_dot(px, py, C_CYAN, C_TXT);
    cv_text(DX + 8, DY + 17, &FONT_XS, "Y MIX", C_LBL);
    cv_text(DX + 8, DY + 79, &FONT_XS, "X DRIVE", C_LBL);
    /* the filter's response, 30 Hz .. 18 kHz */
    for (i = 0; i < 108; i++) {
        float f = 30.0f * fm_powf(600.0f, (float)i / 107.0f), w = f / fc, m;
        m = 1.0f / fm_sqrtf((1.0f - w * w) * (1.0f - w * w) + w * w * k * k);
        ys[i] = y16(fm_clampf((float)(DY + 44) - 20.0f * fm_log2f(m) * 0.30103f * 1.6f, (float)(DY + 20), (float)(DY + 94)));
    }
    ui_curve(ys, 108, DX + 110, 110, DY + 96);
    cv_text(DX + 112, DY + 17, &FONT_XS, "FILTER", C_LBL);
}

/* VOICE: the voices (lit while they sound, with their notes) and the unison copies across the stereo field */
static void disp_voice(void)
{
    int32_t mode = clamp(iround(pg.p[SPLFM_VOICES]), 0, 2), nv = mode == 2 ? 8 : mode == 1 ? 4 : 1, i, j;
    int32_t nu = clamp(iround(pg.p[SPLFM_UNISON]), 1, 7);
    float spread = pg.p[SPLFM_SPREAD], det = pg.p[SPLFM_DETUNE];
    char t[8];
    if (mode == 2)
        nu = 1;
    else if (mode == 1 && nu > (int32_t)syn.uni_cap)
        nu = (int32_t)syn.uni_cap;
    /* the voices: a column of lanes on the left */
    for (i = 0; i < nv; i++) {
        const splfm_voice_t *v = &syn.v[i];   /* (the audio's state, read only) */
        int32_t lh = nv == 8 ? 9 : nv == 4 ? 18 : 30, y = DY + 20 + i * (lh + 1), on = v->stage != 0;
        uint32_t lvl = on ? (uint32_t)(fm_clampf((float)v->env, 0.0f, 1.0f) * 255.0f) : 0u;
        frame_rect(DX + 6, y, 74, lh, RGB(11, 13, 16), on ? scale565(grad[i * 28], 140u) : C_CHIPBD);
        if (on) {
            cv_rect(DX + 7, y + 1, (int32_t)(lvl * 72u / 255u), lh - 2, scale565(grad[i * 28], 50u + lvl / 3u));
            note_name(v->note, t);
            if (lh >= 15)
                cv_text(DX + 10, y + (lh - 15) / 2, &FONT_XS, t, C_TXT);
        }
    }
    /* the copies: a wave each, placed by their pan, stacked by their detune */
    cv_rect(DX + 150, DY + 18, 1, 62, C_TRACK);   /* the centre */
    cv_text(DX + 92, DY + 80, &FONT_XS, "L", C_LBL);
    cv_text(DX + 204, DY + 80, &FONT_XS, "R", C_LBL);
    for (j = 0; j < nu; j++) {
        float tpos = nu == 1 ? 0.0f : -1.0f + 2.0f * (float)j / (float)(nu - 1);
        int32_t cx = DX + 150 + (int32_t)(tpos * spread * 52.0f), cy = DY + 26 + j * (44 / (nu > 1 ? nu - 1 : 1));
        uint16_t c = grad[clamp(112 + (int32_t)(tpos * 100.0f), 0, VW - 1)];
        int32_t px = 0, py = 0, k;
        if (nu == 1)
            cy = DY + 48;
        for (k = 0; k <= 36; k++) {      /* a little saw-ish cycle, squeezed by its detune */
            float ph = (float)k / 36.0f * (1.0f + tpos * det * 0.25f);
            int32_t x = cx - 18 + k, y = cy - (int32_t)(fm_sinf(6.2831853f * ph) * 6.0f);
            if (k)
                cv_line(px, py, x, y, c);
            px = x, py = y;
        }
    }
}

/* SUB: the sub's wave under the note's (an octave or two down), and the noise as a band, bright to dark */
static void disp_sub(void)
{
    static int16_t ys[200];
    int32_t oct = iround(pg.p[SPLFM_SUB_OCT]) <= -2 ? 4 : 2, sq = iround(pg.p[SPLFM_SUB_SHAPE]) == 1, i;
    float lvl = pg.p[SPLFM_SUB_LEVEL], nl = pg.p[SPLFM_NOISE_LEVEL], col = pg.p[SPLFM_NOISE_COLOR];
    uint32_t seed = 0x1234567u;
    float lp = 0.0f, a = fm_exp2f(-col * 6.49f);   /* (the picture's low-pass: as the noise's, on 200 points) */
    float comp = fm_clampf(fm_sqrtf((2.0f - a) / a), 1.0f, 6.0f);   /* (its level kept, as the engine's) */
    for (i = 0; i < 200; i++) {          /* the note, dashed, for scale: 4 cycles */
        float ph = (float)i / 50.0f;
        if (i % 4 < 2)
            cv_pset(DX + 12 + i, DY + 40 - (int32_t)(fm_sinf(6.2831853f * ph) * 10.0f), C_BACK);
    }
    for (i = 0; i < 200; i++) {          /* the sub */
        float ph = (float)i / (50.0f * (float)oct);
        float y = sq ? (ph - (float)(int32_t)ph < 0.5f ? 1.0f : -1.0f) : fm_sinf(6.2831853f * ph);
        ys[i] = y16((float)(DY + 40) - y * (4.0f + lvl * 14.0f));
    }
    ui_curve(ys, 200, DX + 12, 12, -1);
    for (i = 0; i < 200; i++) {          /* the noise, along the bottom */
        float w;
        seed ^= seed << 13;
        seed ^= seed >> 17;
        seed ^= seed << 5;
        w = (float)(int32_t)seed * 4.656612873e-10f;
        lp += (w - lp) * a;
        ys[i] = y16((float)(DY + 80) - fm_clampf(lp * comp * (3.0f + nl * 15.0f), -15.0f, 15.0f));
    }
    ui_curve(ys, 200, DX + 12, 112, -1);
    cv_text(DX + 6, DY + 17, &FONT_XS, "SUB", C_LBL);
    cv_text(DX + 6, DY + 62, &FONT_XS, "NOISE", C_LBL);
}

/* FILTER: the response of the type picked, 30 Hz .. 18 kHz, its cutoff marked; key tracking as a fan of cutoffs */
static float filt_mag(int32_t type, float w, float k)   /* the SVF's magnitude at w = f / fc */
{
    float w2 = w * w, d = fm_sqrtf((1.0f - w2) * (1.0f - w2) + w2 * k * k);
    switch (type) {
    case 1: {
        float d2 = fm_sqrtf((1.0f - w2) * (1.0f - w2) + w2 * 2.0f);
        return 1.0f / (d * d2);
    }
    case 2: return k * w / d;
    case 3: return w2 / d;
    case 4: return fm_fabsf(1.0f - w2) / d;
    default: return 1.0f / d;
    }
}
static void disp_filter(void)
{
    static int16_t ys[200];
    int32_t type = clamp(iround(pg.p[SPLFM_FILTER_TYPE]), 0, 4), i, j;
    float fc = pg.p[SPLFM_CUTOFF], k = 2.0f - 1.9f * pg.p[SPLFM_RES], trk = pg.p[SPLFM_KEY_TRACK];
    for (j = -1; j <= 1; j += 2)         /* key tracking: where the cutoff goes an octave either way */
        if (trk > 0.01f) {
            float f2 = fc * fm_exp2f((float)j * trk), x = fm_log2f(f2 / 30.0f) / fm_log2f(600.0f) * 199.0f;
            int32_t xi = DX + 12 + clamp((int32_t)x, 0, 199), y;
            for (y = DY + 20; y < DY + 94; y += 4)
                cv_pset(xi, y, C_TRACK);
        }
    {                                    /* the cutoff */
        float x = fm_log2f(fc / 30.0f) / fm_log2f(600.0f) * 199.0f;
        int32_t xi = DX + 12 + clamp((int32_t)x, 0, 199), y;
        for (y = DY + 20; y < DY + 94; y += 2)
            cv_pset(xi, y, C_BACK);
    }
    for (i = 0; i < 200; i++) {
        float f = 30.0f * fm_powf(600.0f, (float)i / 199.0f), m = filt_mag(type, f / fc, k);
        ys[i] = y16(fm_clampf((float)(DY + 50) - 20.0f * fm_log2f(m + 1e-6f) * 0.30103f * 1.2f, (float)(DY + 20), (float)(DY + 94)));
    }
    ui_curve(ys, 200, DX + 12, 12, DY + 94);
    if (pg.p[SPLFM_FILTER_DRIVE] > 0.01f) {   /* drive: a mark, brighter as it goes */
        char t[12];
        t[0] = 0;
        text_cat(t, "DRIVE");
        cv_text(DX + VW - 8 - text_w(&FONT_XS, t), DY + 79, &FONT_XS, t,
                scale565(C_CYAN, 80u + (uint32_t)(pg.p[SPLFM_FILTER_DRIVE] * 175.0f)));
    }
}

static int on_page(uint32_t pgi, int32_t id)   /* the parameter is one of the page's knobs or switches */
{
    page_t p = page_of(pgi);
    uint32_t j;
    for (j = 0; j < 4u; j++)
        if (p.knob[j] == id)
            return 1;
    return p.chip[0] == id || p.chip[1] == id;
}

static void draw_display(uint32_t now)
{
    char t[24], s[40];
    const page_t *p = &PAGES[pg.page];
    cv_begin(240, 102, C_BG);
    frame_rect(DX, DY, VW, DH, C_BOX, C_BORDER);
    if (pg.page != PG_FX)
        ui_grid(DX, DY, VW, DH, 28, 24);
    switch (pg.page) {
    case PG_OSC: disp_osc(); break;
    case PG_FM: disp_fm(); break;
    case PG_ENV: disp_env(); break;
    case PG_LFO: disp_lfo(); break;
    case PG_FX: disp_fx(); break;
    case PG_VOICE: disp_voice(); break;
    case PG_SUB: disp_sub(); break;
    case PG_FILTER: disp_filter(); break;
    case PG_MENV: disp_menv(); break;
    case PG_MATRIX: disp_matrix(); break;
    case PG_LFO2: disp_lfo2(); break;
    case PG_SPACE: disp_space(); break;
    case PG_GLOBAL: disp_global(); break;
    case PG_ARP: disp_arp(); break;
    case PG_SEQ: disp_seq(); break;
    case PG_BANKS: disp_banks(); break;
    }
    cv_rect(DX + 1, DY + 1, VW - 2, 15, C_BOX);   /* the title bar, over the picture */
    if (pg.page == PG_OSC) {             /* WAVETABLE and the table's name */
        char ti[32];
        ti[0] = 0;
        text_cat(ti, p->title);
        text_cat(ti, "  ");
        text_cat(ti, SPLFM_TABLE_NAMES[clamp(iround(pg.p[SPLFM_TABLE]), 0, (int32_t)SPLFM_NTABLES - 1)]);
        cv_text(DX + 5, DY + 1, &FONT_XS, ti, C_CYAN);
        if (!(pg.flash_id >= 0 && now < pg.flash_until && on_page(pg.page, pg.flash_id))) {   /* the frame, as it plays */
            char n[4];
            int32_t v = viz_voice(display_viz.on);
            ti[0] = 0;
            text_cat(ti, "F ");
            int_text(iround(fm_clampf(osc_pos(v), 0.0f, 1.0f) * 31.0f) + 1, n);
            text_cat(ti, n);
            text_cat(ti, "/32");
            cv_text(DX + VW - 5 - text_w(&FONT_XS, ti), DY + 1, &FONT_XS, ti, v >= 0 ? C_TXT : C_LBL);
        }
    } else if (pg.page == PG_MATRIX) {   /* MOD MATRIX and the slot on the knobs */
        char ti[32], n[4];
        ti[0] = 0;
        text_cat(ti, p->title);
        text_cat(ti, "  SLOT ");
        int_text((int32_t)pg.slot + 1, n);
        text_cat(ti, n);
        cv_text(DX + 5, DY + 1, &FONT_XS, ti, C_CYAN);
    } else {
        cv_text(DX + 5, DY + 1, &FONT_XS, p->title, C_CYAN);
    }
    s[0] = 0;
    if (pg.flash_id >= 0 && now < pg.flash_until && on_page(pg.page, pg.flash_id)) {   /* turned last, for a moment */
        text_cat(s, P_LABEL[pg.flash_id]);
        text_cat(s, " ");
        p_text((uint32_t)pg.flash_id, pg.p[pg.flash_id], t);
        text_cat(s, t);
        cv_text(DX + VW - 5 - text_w(&FONT_XS, s), DY + 1, &FONT_XS, s, C_TXT);
    }
    cv_blit(0, 20);
}

static void draw_seq_knobs(uint32_t now);
static void draw_knobs(uint32_t now)
{
    page_t pv = page_of(pg.page);
    const page_t *p = &pv;
    uint32_t j;
    char t[16];
    if (pg.page == PG_SEQ) {
        draw_seq_knobs(now);
        return;
    }
    if (pg.page == PG_BANKS) {           /* no knobs here: how to use it */
        cv_begin(240, 62, C_BG);
        cv_text(120 - text_w(&FONT_XS, "TURN PRESET TO CHOOSE A BANK") / 2, 14, &FONT_XS, "TURN PRESET TO CHOOSE A BANK", C_TXT);
        cv_text(120 - text_w(&FONT_XS, "THEN PRESET STEPS THROUGH ITS SOUNDS") / 2, 30, &FONT_XS,
                "THEN PRESET STEPS THROUGH ITS SOUNDS", C_LBL);
        cv_text(120 - text_w(&FONT_XS, "GLO: BACK") / 2, 46, &FONT_XS, "GLO: BACK", C_LBL2);
        cv_blit(0, 122);
        return;
    }
    cv_begin(240, 62, C_BG);
    for (j = 0; j < 4u; j++) {
        int32_t x = 8 + (int32_t)j * 56, id = p->knob[j], lit = id >= 0 && id == pg.flash_id && now < pg.flash_until;
        const char *label = id >= 0 ? P_LABEL[id] : "FREE";
        if (lit)
            cv_rect(x, 0, 54, 62, C_LITBG);
        ui_ring(x + 27, 16, id >= 0 ? p_norm((uint32_t)id, pg.p[id]) : 0.0f, lit);
        if (id >= 0)
            p_text((uint32_t)id, pg.p[id], t);
        else
            t[0] = '-', t[1] = 0;
        cv_text(x + 27 - text_w(&FONT_B, t) / 2, 29, &FONT_B, t, C_TXT);
        cv_text(x + 27 - text_w(&FONT_XS, label) / 2, 45, &FONT_XS, label, C_LBL);
        if (pg.page == PG_FX && (j == 2u || j == 3u))   /* the X/Y pad's knobs */
            cv_text(x + 3, 0, &FONT_XS, j == 2u ? "X" : "Y", C_CYAN);
    }
    cv_blit(0, 122);
}

static void ui_footer(int32_t y, int left_preset)
{
    char t[40], v[12];
    uint32_t pct = plat_master() * 100u / 4096u;
    t[0] = 0;
    if (ui.save_mode) {                  /* the save screen: how it works */
        static const char *const HOW = "PRESET: SLOT  SAVE: SAVE IT  OTHER: CANCEL";   /* (centred: it fills the width) */
        cv_text((240 - text_w(&FONT_XS, HOW)) / 2, y, &FONT_XS, HOW, C_CYAN);
        return;
    }
    if (pg.detail) {                     /* GLO: where the CPU goes (voice, fx, limiter) */
        static const char *const N[DSP_N] = {"VC ", " FX ", " LM "};
        uint32_t i;
        for (i = 0; i < DSP_N; i++) {
            text_cat(t, N[i]);
            int_text(dsp_pct[i], v);
            text_cat(t, v);
        }
    } else if (left_preset) {
        text_cat(t, set.preset >= USER_BASE ? "USER " : "PRESET ");
        preset_num(v);
        text_cat(t, v);
        if (ui.arp)
            text_cat(t, ui.arp == 2u ? "  LATCH" : "  ARP");
        if (ui.seq_rec)
            text_cat(t, "  REC");
        else if (ui.seq_play)
            text_cat(t, "  SEQ");
    } else {
        text_cat(t, "COLOR ");
        text_cat(t, PAL_NAME[set.palette]);
    }
    cv_text(8, y, &FONT_XS, t, C_LBL2);
    t[0] = 0;
    if (pg.detail) {                     /* GLO: the heaviest block lately, and the audio's dropouts since boot */
        static uint32_t pk, pk_at;
        uint32_t now = plat_ms();
        if (dsp_peak > pk || now - pk_at >= 2000u) {   /* (held 2 s) */
            pk = dsp_peak;
            pk_at = now;
            dsp_peak = 0;
        }
        text_cat(t, "PK ");
        int_text((int32_t)pk, v);
        text_cat(t, v);
        text_cat(t, "%  XR ");
        int_text((int32_t)plat_xruns(), v);
        text_cat(t, v);
        cv_text(232 - text_w(&FONT_XS, t), y, &FONT_XS, t, plat_xruns() ? C_TXT : C_LBL2);
        return;
    }
    text_cat(t, "VOL ");
    int_text((int32_t)pct, v);
    text_cat(t, v);
    text_cat(t, "%  CPU ");
    int_text((int32_t)plat_cpu_pct(), v);
    text_cat(t, v);
    text_cat(t, "%");
    cv_text(232 - text_w(&FONT_XS, t), y, &FONT_XS, t, C_LBL2);
}

/* ---- the sequencer: the pattern is the settings' (SAVE keeps it); the engine plays a copy, sent through the queue */
static void seq_say(const char *a, uint32_t step, int32_t note)   /* "STEP 3  C#4" (a rest: "REST") */
{
    char t[24], v[8];
    t[0] = 0;
    text_cat(t, a);
    int_text((int32_t)step + 1, v);
    text_cat(t, v);
    if (note >= 0)
        note_name(note, v);
    else
        v[0] = 0, text_cat(v, "REST");
    app_say(t, v);
}
static void seq_put(uint32_t i, int32_t note, int acc)
{
    set.seq_note[i] = (int8_t)(note < 0 ? -1 : note > 127 ? 127 : note);
    set.seq_acc = (uint16_t)(acc ? set.seq_acc | 1u << i : set.seq_acc & ~(1u << i));
    set_dirty = 1;
    ev_post(SEV_STEP, i | (set.seq_acc >> i & 1u) << 8, (uint32_t)(set.seq_note[i] + 1));
    ui.redraw = 1;
}
static void seq_enter(int32_t note, uint32_t vel)   /* step entry: the step (a hard press accents it), then the next */
{
    uint32_t i = pg.seq_cur % set.seq_len;
    seq_put(i, note, note >= 0 && vel >= 100u);
    seq_say("STEP ", i, note);
    pg.seq_cur = (i + 1u) % set.seq_len;
}
static void seq_rec_toggle(void)
{
    ui.seq_rec = (uint8_t)!ui.seq_rec;
    if (ui.seq_rec)
        pg.seq_cur = 0;
    app_say("REC", ui.seq_rec ? "STEP 1" : "OFF");
    ui.redraw = 1;
}
static void seq_play_toggle(void)
{
    ui.seq_play = (uint8_t)!ui.seq_play;
    ev_post(SEV_SEQ, ui.seq_play, 0);
    app_say("SEQ", ui.seq_play ? "PLAY" : "STOP");
    ui.redraw = 1;
}
static void seq_knob(uint32_t j, int32_t e)   /* K1 the step, K2 its note (below the lowest: a rest), K3 its accent, K4 the length */
{
    uint32_t i = pg.seq_cur % set.seq_len;
    int32_t note = set.seq_note[i];
    pg.seq_knob = (int32_t)j;
    pg.seq_until = (int32_t)(plat_ms() + 1500u);
    ui.redraw = 1;
    switch (j) {
    case 0:
        pg.seq_cur = (uint32_t)((((int32_t)i + e) % (int32_t)set.seq_len + (int32_t)set.seq_len) % (int32_t)set.seq_len);
        seq_say("STEP ", pg.seq_cur, set.seq_note[pg.seq_cur]);
        return;
    case 1:
        if (note < 0) {                  /* from a rest: the note before it (or C4) */
            uint32_t k;
            if (e < 0)
                return;
            note = 60;
            for (k = 1; k < SPLFM_STEPS; k++)
                if (set.seq_note[(i + SPLFM_STEPS - k) % SPLFM_STEPS] >= 0) {
                    note = set.seq_note[(i + SPLFM_STEPS - k) % SPLFM_STEPS];
                    break;
                }
        } else {
            note += e;
            if (note < 12)
                note = -1;
        }
        seq_put(i, note, (int)(set.seq_acc >> i & 1u));
        seq_say("STEP ", i, set.seq_note[i]);
        return;
    case 2:
        seq_put(i, note, e > 0);
        app_say("ACCENT", e > 0 ? "ON" : "OFF");
        return;
    default: {
        char t[4];
        int32_t len = clamp((int32_t)set.seq_len + e, 1, (int32_t)SPLFM_STEPS);
        set.seq_len = (uint8_t)len;
        set_dirty = 1;
        ev_post(SEV_LEN, (uint32_t)len, 0);
        pg.seq_cur %= (uint32_t)len;
        int_text(len, t);
        app_say("LENGTH", t);
        return;
    }
    }
}
static void draw_seq_knobs(uint32_t now)
{
    static const char *const L[4] = {"STEP", "NOTE", "ACCENT", "LENGTH"};
    uint32_t i = pg.seq_cur % set.seq_len, j;
    int32_t note = set.seq_note[i];
    char t[12];
    cv_begin(240, 62, C_BG);
    for (j = 0; j < 4u; j++) {
        int32_t x = 8 + (int32_t)j * 56, lit = pg.seq_knob == (int32_t)j && (int32_t)(now - (uint32_t)pg.seq_until) < 0;
        float norm;
        t[0] = 0;
        switch (j) {
        case 0: int_text((int32_t)i + 1, t); norm = (float)i / 15.0f; break;
        case 1:
            if (note >= 0)
                note_name(note, t);
            else
                text_cat(t, "REST");
            norm = note < 0 ? 0.0f : (float)note / 127.0f;
            break;
        case 2: text_cat(t, set.seq_acc >> i & 1u ? "ON" : "OFF"); norm = (float)(set.seq_acc >> i & 1u); break;
        default: int_text(set.seq_len, t); norm = (float)(set.seq_len - 1u) / 15.0f; break;
        }
        if (lit)
            cv_rect(x, 0, 54, 62, C_LITBG);
        ui_ring(x + 27, 16, norm, lit);
        cv_text(x + 27 - text_w(&FONT_B, t) / 2, 29, &FONT_B, t, C_TXT);
        cv_text(x + 27 - text_w(&FONT_XS, L[j]) / 2, 45, &FONT_XS, L[j], C_LBL);
    }
    cv_blit(0, 122);
}

static void draw_chips(void)
{
    const page_t *p = &PAGES[pg.page];
    uint32_t j;
    char t[16];
    cv_begin(240, 56, C_BG);
    if (pg.page == PG_MATRIX) {          /* SELECT: the slot on the knobs */
        int32_t x;
        frame_rect(8, 2, 110, 20, C_CHIP, C_CHIPBD);
        x = cv_text(13, 4, &FONT_XS, "SEL", C_LBL2);
        cv_text(x + 5, 4, &FONT_XS, "SLOT", C_LBL);
        int_text((int32_t)pg.slot + 1, t);
        cv_text(113 - text_w(&FONT_B, t), 3, &FONT_B, t, C_TXT);
    } else if (pg.page == PG_SEQ) {      /* how to enter steps */
        cv_text(12, 4, &FONT_XS, ui.seq_rec ? "KEYS FILL STEPS   REST: SEL, OR BOTH OCT" : "REC: STEP ENTRY   PLAY: START / STOP",
                ui.seq_rec ? C_CYAN : C_LBL2);
    } else if (p->chip[0] < 0)
        cv_text(12, 4, &FONT_XS, "NO SWITCHES ON THIS PAGE", C_LBL2);
    for (j = 0; j < 2u; j++) {
        int32_t id = p->chip[j], x = 8 + (int32_t)j * 114;
        if (id < 0)
            continue;
        frame_rect(x, 2, 110, 20, C_CHIP, C_CHIPBD);
        p_text((uint32_t)id, pg.p[id], t);
        /* the encoder's name, then the label; the name left out when the value would meet them ("GLIDE ALWAYS") */
        if (x + 5 + text_w(&FONT_XS, j ? "ALGO" : "SEL") + 5 + text_w(&FONT_XS, P_LABEL[id]) + 2 <=
            x + 105 - text_w(&FONT_B, t))
            x = cv_text(x + 5, 4, &FONT_XS, j ? "ALGO" : "SEL", C_LBL2);
        cv_text(x + 5, 4, &FONT_XS, P_LABEL[id], C_LBL);
        cv_text(8 + (int32_t)j * 114 + 105 - text_w(&FONT_B, t), 3, &FONT_B, t, C_TXT);
    }
    cv_rect(8, 30, 224, 1, C_BORDER);
    ui_footer(34, 1);
    cv_blit(0, 184);
}

/* ---- the Play view ---- */
static int16_t scope_snap[SCOPE_N] PLAT_POOL;   /* (16 KB with the ring and the window: in the pool, RAM kept for F2b) */
static float hann[512] PLAT_POOL;

static void draw_play_name(void)
{
    char t[40], v[8];
    int32_t note = sounding;
    cv_begin(240, 52, C_BG);
    upper(edit_name_now(), t);           /* (a sound the Lab sent: its name) */
    cv_text(8, 0, &FONT_L, t, C_TXT);
    t[0] = 0;
    text_cat(t, "NOTE ");
    if (note >= 0)
        note_name(note, v);
    else
        v[0] = '-', v[1] = 0;
    text_cat(t, v);
    text_cat(t, "   OCT ");
    octave_text(v);
    text_cat(t, v);
    text_cat(t, "   ");
    p_text(SPLFM_VOICES, pg.p[SPLFM_VOICES], v);
    text_cat(t, v);
    if (iround(pg.p[SPLFM_UNISON]) > 1 && iround(pg.p[SPLFM_VOICES]) != 2) {
        text_cat(t, " X");
        int_text(clamp(iround(pg.p[SPLFM_UNISON]), 1, iround(pg.p[SPLFM_VOICES]) == 1 ? (int32_t)syn.uni_cap : 7), v);
        text_cat(t, v);
    }
    cv_text(9, 34, &FONT_XS, t, C_LBL);
    if (pg.flash_id >= 0 && plat_ms() < pg.flash_until) {   /* a knob turned here: the last page's parameter */
        char s[32];
        s[0] = 0;
        text_cat(s, P_LABEL[pg.flash_id]);
        text_cat(s, " ");
        p_text((uint32_t)pg.flash_id, pg.p[pg.flash_id], v);
        text_cat(s, v);
        cv_text(232 - text_w(&FONT_XS, s), 34, &FONT_XS, s, C_TXT);
    }
    cv_blit(0, 20);
}

static void scope_take(void)             /* the latest output, from the audio interrupt's ring */
{
    uint32_t w = scope_w, i;
    for (i = 0; i < SCOPE_N; i++)
        scope_snap[i] = scope_ring[(w - SCOPE_N + i) & (SCOPE_N - 1u)];
}

static void draw_scope(int32_t y0, int32_t h)
{
    static int16_t ys[VW - 2];
    int32_t i, t0 = 0, mid = y0 + h / 2, peak = 1, span, look;
    float g, f = splfm_freq(&syn), step;
    /* two cycles of the note playing (the engine's pitch, read only), 5 to 90 ms; the trigger looks back a cycle */
    span = clamp((int32_t)(2.0f * (float)SR / (f > 1.0f ? f : 1.0f)), 222, (int32_t)SCOPE_N / 2 - 8);
    look = clamp(span / 2 + 8, 16, (int32_t)SCOPE_N / 2);
    step = (float)span / (float)(VW - 2);
    frame_rect(DX, y0, VW, h, C_BOX, C_BORDER);
    ui_grid(DX, y0, VW, h, 28, 26);
    cv_rect(DX + 1, mid, VW - 2, 1, RGB(35, 40, 49));
    t0 = (int32_t)SCOPE_N - span - look;
    for (i = t0 + look; i > t0; i--)     /* the last rising zero crossing that leaves room: the trace stands still */
        if (scope_snap[i - 1] < 0 && scope_snap[i] >= 0) {
            t0 = i;
            break;
        }
    for (i = 0; i < span; i++) {
        int32_t a = scope_snap[t0 + i];
        a = a < 0 ? -a : a;
        peak = a > peak ? a : peak;
    }
    g = (float)(h / 2 - 8) / (float)(peak > 800 ? peak : 800);   /* auto gain, smoothed: quiet notes fill it too */
    pg.scope_gain += (g - pg.scope_gain) * 0.25f;
    for (i = 0; i < VW - 2; i++) {       /* each column the mean of the samples it spans (one sample a column aliases) */
        int32_t j0 = t0 + (int32_t)((float)i * step), j1 = t0 + (int32_t)((float)(i + 1) * step), j, sum = 0;
        float v;
        if (j1 <= j0)
            j1 = j0 + 1;
        for (j = j0; j < j1; j++)
            sum += scope_snap[j];
        v = (float)sum / (float)(j1 - j0);
        ys[i] = y16(fm_clampf((float)mid - v * pg.scope_gain, (float)(y0 + 3), (float)(y0 + h - 4)));
    }
    ui_curve(ys, VW - 2, DX + 1, 1, y0 + h - 2);
}

static void draw_bars(int32_t y0, int32_t h)
{
    static const uint16_t F[28] = {60, 80, 105, 140, 185, 245, 320, 420, 550, 720, 940, 1230, 1600, 2050, 2600, 3300,
                                   4150, 5200, 6400, 7800, 9300, 10800, 12400, 14000, 15500, 17000, 18500, 20000};
    uint32_t b, i;
    for (b = 0; b < 28u; b++) {          /* Goertzel at each band's centre, over the last 512 samples, Hann-windowed */
        float c = 2.0f * fm_cosf(6.2831853f * (float)F[b] / (float)SR), s1 = 0, s2 = 0, m, db, lv;
        int32_t bh, x;
        for (i = 0; i < 512u; i++) {
            float s0 = (float)scope_snap[SCOPE_N - 512u + i] * (1.0f / 32768.0f) * hann[i] + c * s1 - s2;
            s2 = s1;
            s1 = s0;
        }
        m = s1 * s1 + s2 * s2 - c * s1 * s2;
        db = 10.0f * fm_log2f(m + 1e-12f) * 0.30103f;
        lv = fm_clampf((db + 30.0f) / 52.0f, 0.0f, 1.0f);
        pg.bars[b] = lv > pg.bars[b] ? lv : pg.bars[b] * 0.82f;
        bh = 2 + (int32_t)(pg.bars[b] * (float)(h - 3));
        x = DX + (int32_t)b * 8;
        cv_rect(x, y0 + h - bh, 6, bh, grad[clamp((int32_t)b * 8 + 3, 0, VW - 1)]);
        cv_rect(x, y0 + h - bh, 6, 1, white_mix(grad[clamp((int32_t)b * 8 + 3, 0, VW - 1)]));
    }
}

static void draw_play_viz(void)
{
    scope_take();
    cv_begin(240, 144, C_BG);
    if (pg.view == 0) {
        draw_scope(2, 106);
        draw_bars(114, 28);
    } else if (pg.view == 1) {
        draw_scope(2, 140);
    } else {
        frame_rect(DX, 2, VW, 140, C_BOX, C_BORDER);
        ui_grid(DX, 2, VW, 140, 28, 28);
        draw_bars(6, 134);
    }
    cv_blit(0, 72);
}

static void draw_play_footer(void)
{
    cv_begin(240, 24, C_BG);
    cv_rect(8, 2, 224, 1, C_BORDER);
    ui_footer(6, 0);
    cv_blit(0, 216);
}

/* the whole screen, or (live) only what moves */
static void ui_draw(int live)
{
    uint32_t now = plat_ms();
    if (pg.page == PG_PLAY) {
        if (!live) {
            draw_header(now);
            draw_play_name();
            draw_play_footer();
        }
        draw_play_viz();
        return;
    }
    if (!live) {
        draw_header(now);
        draw_knobs(now);
        draw_chips();
    }
    if (pg.page == PG_OSC || pg.page == PG_FM || pg.page == PG_ENV || pg.page == PG_MENV || pg.page == PG_LFO || pg.page == PG_LFO2)
        take_display_viz();
    draw_display(now);
}


/* ------------------------------------------------------------------ intro --- */
/* the first 3.6 s after the boot screen: a scope trace draws across, breathes, then flattens into the rule under
 * the SPLFM-MINI1 wordmark, over a loading bar. Black to graphite, SPLNTR cyan and white (the
 * brand's). The sound is up from the start: the keys play over it, and a button or a knob ends it */
#define INTRO_MS 3600u
#define C_INK RGB(34, 211, 238)          /* SPLNTR cyan */
static uint16_t intro_bg(int32_t y)      /* black at the top to graphite at the bottom */
{
    uint32_t t = (uint32_t)clamp(y, 0, 239);
    return mix565(5u + t * 21u / 239u, 6u + t * 23u / 239u, 8u + t * 26u / 239u);
}
static uint16_t ink_mix(uint16_t c, uint32_t a, int32_t y)   /* c over the background at y, a of 256 */
{
    uint16_t b = intro_bg(y);
    uint32_t r = ((c >> 11) & 31u) * a + ((b >> 11) & 31u) * (256u - a);
    uint32_t g = ((c >> 5) & 63u) * a + ((b >> 5) & 63u) * (256u - a);
    uint32_t bl = (c & 31u) * a + (b & 31u) * (256u - a);
    return (uint16_t)((r >> 8) << 11 | (g >> 8) << 5 | (bl >> 8));
}
static float smooth01(float x) { x = fm_clampf(x, 0.0f, 1.0f); return x * x * (3.0f - 2.0f * x); }

/* the trace at x (0..1), time t: two calm cycles with a little FM breathing in them; its height falls to nothing as
 * it settles into the title's rule */
static float intro_wave(float x, float t, float amp)
{
    float idx = 0.45f + 0.35f * fm_sinf(t * 2.2f);
    return fm_sinf(6.2831853f * (2.0f * x - t * 0.35f) + idx * fm_sinf(6.2831853f * (4.0f * x + t * 0.2f))) * amp *
           fm_sinf(3.14159265f * x);     /* (pinned at both ends) */
}

static void intro_scene(int32_t y0, int32_t h, uint32_t ms)
{
    float t = (float)ms / 1000.0f;
    int32_t y, i, cy = 116;              /* (the rule's row: where the trace comes to rest) */
    float draw = smooth01(t / 0.9f);     /* the trace's head, across in 0.9 s */
    float settle = smooth01((t - 1.5f) / 0.8f);    /* 1.5 .. 2.3 s: flat, and in to the rule's width */
    float word = smooth01((t - 1.9f) / 0.6f);      /* the wordmark, from 1.9 s */
    cv_begin(240, (uint32_t)h, C_BG);
    for (y = 0; y < h; y++)
        cv_rect(0, y, 240, 1, intro_bg(y0 + y));
    for (i = 1; i < 6; i++) {            /* a faint scope grid */
        cv_rect(i * 40, 40 - y0, 1, 128, ink_mix(C_INK, 14u, 104));
        if (i < 4)
            cv_rect(0, 40 + i * 32 - y0, 240, 1, ink_mix(C_INK, 14u, 104));
    }
    {                                    /* the trace: drawn in, breathing, then settled into the rule: one smooth
                                          * stroke (a pixel and a half wide) in a soft halo, placed in sixteenths of a
                                          * pixel, so its bends and its slow rise and fall never step */
        float amp = 20.0f * (1.0f - settle), half = 100.0f - 25.0f * settle;   /* (200 px wide down to the rule's 150) */
        int32_t n = (int32_t)(draw * 240.0f), j, pass, px = 0, py = 0;
        uint16_t core = settle < 1.0f ? white_mix(C_INK) : C_INK;
        static const uint8_t HALO[3] = {36, 96, 0};   /* the halo's two rings, then the line (0: core) */
        static const uint8_t HW[3] = {40, 24, 12};    /* their half widths, sixteenths */
        for (pass = 0; pass < 3 && cy + 28 >= y0 && cy - 28 < y0 + h; pass++)   /* (in this strip only) */
            for (j = 0; j <= n && j < 240; j += HALO[pass] ? 2 : 1) {   /* (the soft halo: a point every 2 px) */
                float x = (float)j / 239.0f;
                int32_t sx = (int32_t)((120.0f + (x * 2.0f - 1.0f) * half) * 16.0f);
                int32_t sy = (int32_t)(((float)(cy - y0) + intro_wave(x, t, amp)) * 16.0f);
                if (j)
                    stroke_seg_w(px, py, sx, sy, HALO[pass] ? ink_mix(C_INK, HALO[pass], cy) : core, HW[pass]);
                px = sx, py = sy;
            }
        if (n > 0 && n < 240) {          /* the drawing head: a bright point in a halo */
            float hx = (float)px / 16.0f, hy = (float)py / 16.0f;
            aa_disc(hx, hy, 4.0f, ink_mix(C_INK, 70u, cy));
            aa_disc(hx, hy, 2.6f, ink_mix(C_INK, 150u, cy));
            aa_disc(hx, hy, 1.5f, C_TXT);
        }
    }
    if (word > 0.0f) {                   /* SPLFM-MINI1, white, rising in over the rule */
        uint32_t a = (uint32_t)(word * 255.0f);
        const char *title = "SPLFM-MINI1";
        int32_t w = text_w(&FONT_L, title);
        cv_text((240 - w) / 2, 78 - y0 + (int32_t)((1.0f - word) * 8.0f), &FONT_L, title, ink_mix(C_TXT, a, 92));
        if (t > 2.3f) {
            uint32_t b = (uint32_t)(smooth01((t - 2.3f) / 0.5f) * 255.0f);
            const char *tag = "FM WAVETABLE SYNTH BY SPLNTR";
            cv_text((240 - text_w(&FONT_XS, tag)) / 2, 124 - y0, &FONT_XS, tag, ink_mix(C_INK, b, 130));
        }
    }
    if (t > 2.3f) {                      /* a spectrum pulsing under it */
        for (i = 0; i < 20; i++) {
            float lv = 0.5f + 0.5f * fm_sinf(t * 7.0f + (float)i * 0.9f) * fm_sinf(t * 3.1f + (float)i * 0.37f);
            int32_t bh = 2 + (int32_t)(lv * smooth01((t - 2.3f) / 0.5f) * 22.0f * (1.0f - (float)i / 26.0f));
            cv_rect(40 + i * 8, 172 - bh - y0, 6, bh, ink_mix(C_INK, 90u + (uint32_t)(i * 6), 160));
        }
    }
    {                                    /* the loading bar, the whole intro long */
        float f = fm_clampf((float)ms / (float)(INTRO_MS - 200u), 0.0f, 1.0f);
        const char *lb = f < 1.0f ? "LOADING" : "READY";
        cv_rect(40, 200 - y0, 160, 2, ink_mix(C_INK, 40u, 200));
        cv_rect(40, 200 - y0, (int32_t)(f * 160.0f), 2, C_INK);
        cv_text((240 - text_w(&FONT_XS, lb)) / 2, 206 - y0, &FONT_XS, lb, C_LBL);
    }
}

static void draw_intro(uint32_t ms)      /* the whole screen, in two strips */
{
    intro_scene(0, 144, ms);
    cv_blit(0, 0);
    intro_scene(144, 96, ms);
    cv_blit(0, 144);
}

static int ui_live(void)                 /* a display that moves by itself: redrawn about 30 times a second */
{
    if (pg.page == PG_OSC || pg.page == PG_FM || pg.page == PG_ENV || pg.page == PG_MENV)   /* while notes sound, and
                                                                                          * once more as they stop */
        return syn.viz.on || viz_pulse_id != display_pulse || pg.viz_shown || (pg.page == PG_OSC && osc_live());
    return pg.page == PG_PLAY || pg.page == PG_LFO || pg.page == PG_LFO2 || pg.page == PG_VOICE || pg.page == PG_SPACE ||
           (pg.page == PG_SEQ && ui.seq_play) ||   /* (the playhead) */
           (pg.page == PG_GLOBAL && ck_ext);       /* (an outside clock's tempo) */
}

static void ui_init(void)              /* (every start: the host simulator's reboot keeps the statics) */
{
    uint32_t i;
    pg.page = PG_PLAY;
    pg.last_page = PG_OSC;
    pg.view = 0;
    pg.detail = 0;
    pg.flash_id = -1;
    pg.intro = 1;
    pg.intro_t0 = plat_ms();
    pg.viz_shown = 0;
    display_pulse = viz_pulse_id;
    pg.lvl = pg.lvl_pk = -60.0f;
    oc.table = -2;                       /* (the OSC page's back frames: worked out again) */
    for (i = 0; i < 512u; i++)
        hann[i] = 0.5f - 0.5f * fm_cosf(6.2831853f * (float)i / 511.0f);
    palette_build(set.palette);
    patch_from_preset();
    pg.trail[0][0] = pg.trail[1][0] = pg.trail[2][0] = pg.p[SPLFM_DRIVE];
    pg.trail[0][1] = pg.trail[1][1] = pg.trail[2][1] = pg.p[SPLFM_MIX];
}

/* -------------------------------------------------------------- the input --- */
/* SEL steps through the five modules, OSC -> FM -> ENV -> LFO -> FX -> OSC (from any other page: OSC). EDIT steps
 * through the open module's pages and wraps to its first (FM has one page: nothing); from any other page: OSC */
static const uint8_t MODULES[5] = {PG_OSC, PG_FM, PG_ENV, PG_LFO, PG_FX};
static const uint8_t MOD_PAGES[5][3] = {
    {PG_OSC, PG_VOICE, PG_SUB}, {PG_FM, 0, 0}, {PG_ENV, PG_MENV, 0}, {PG_LFO, PG_LFO2, PG_MATRIX}, {PG_FX, PG_FILTER, PG_SPACE},
};
static const uint8_t MOD_NPAGES[5] = {3, 1, 2, 3, 3};

static int module_of(uint32_t pgi)      /* 0..4, or -1: not a module's page */
{
    uint32_t m, par = page_parent(pgi);
    for (m = 0; m < 5u; m++)
        if (MODULES[m] == par)
            return (int)m;
    return -1;
}

static uint32_t module_step(uint32_t k)   /* the page SEL or EDIT opens */
{
    int m = module_of(pg.page);
    uint32_t j;
    if (m < 0)
        return PG_OSC;
    if (k == B_SEL)
        return MODULES[(m + 1) % 5];
    for (j = 0; j < MOD_NPAGES[m]; j++)
        if (MOD_PAGES[m][j] == pg.page)
            break;
    return MOD_PAGES[m][(j + 1u) % MOD_NPAGES[m]];
}

static int ui_button(uint32_t k)        /* 1: it was a page's or the Play view's */
{
    uint32_t i;
    if (k == B_SEL || k == B_EDIT) {
        pg.page = pg.last_page = (uint8_t)module_step(k);
        pg.detail = 0;
        if (ann_on())
            ann_say(PAGES[pg.page].tab, 0, ANN_NOW);
        ui.redraw = 1;
        return 1;
    }
    for (i = 0; i < PG_N; i++)
        if (PAGE_BTN[i] == k) {
            if (i == PG_FX && pg.page == PG_FX)   /* FX again: its second page, FILTER */
                pg.page = pg.last_page = PG_FILTER;
            else if (i == PG_FX && pg.page == PG_FILTER)   /* FX a third time: SPACE */
                pg.page = pg.last_page = PG_SPACE;
            else if (i == PG_FX && pg.page == PG_SPACE)
                pg.page = PG_PLAY;
            else if (i == PG_ENV && pg.page == PG_ENV)   /* ENV again: MOD ENV */
                pg.page = pg.last_page = PG_MENV;
            else if (i == PG_ENV && pg.page == PG_MENV)
                pg.page = PG_PLAY;
            else if (i == PG_LFO && pg.page == PG_LFO)   /* LFO again: LFO 2, then the MATRIX */
                pg.page = pg.last_page = PG_LFO2;
            else if (i == PG_LFO && pg.page == PG_LFO2)
                pg.page = pg.last_page = PG_MATRIX;
            else if (i == PG_LFO && pg.page == PG_MATRIX)
                pg.page = PG_PLAY;
            else if (i == PG_GLOBAL && pg.page == PG_GLOBAL)   /* GLO again: the ARP page */
                pg.page = pg.last_page = PG_ARP;
            else if (i == PG_GLOBAL && pg.page == PG_ARP)   /* GLO a third time: BANKS */
                pg.page = pg.last_page = PG_BANKS;
            else if (i == PG_GLOBAL && pg.page == PG_BANKS)
                pg.page = PG_PLAY;
            else if (i == PG_PLAY)
                pg.page = pg.page == PG_PLAY ? pg.last_page : PG_PLAY;
            else if (pg.page == i)
                pg.page = PG_PLAY;
            else
                pg.page = (uint8_t)(pg.last_page = (uint8_t)i);
            pg.detail = pg.page == PG_GLOBAL || pg.page == PG_ARP;   /* (GLO's pages: the CPU breakdown below) */
            if (ann_on()) {
                ann_say(pg.page == PG_PLAY ? "PLAY VIEW" : PAGES[pg.page].tab, 0, ANN_NOW);
            }
            ui.redraw = 1;
            return 1;
        }
    return 0;
}

static void palette_step(int32_t e)
{
    set.palette = (uint8_t)((((int32_t)set.palette + e) % (int32_t)NPAL + (int32_t)NPAL) % (int32_t)NPAL);
    set_dirty = 1;
    palette_build(set.palette);
    app_say("COLOR", PAL_NAME[set.palette]);
}

static int ui_encoder(uint32_t k, int32_t e)   /* 1: used */
{
    page_t pv = page_of(pg.page == PG_PLAY ? pg.last_page : pg.page);
    const page_t *p = &pv;
    if (k >= EN_K1 && k <= EN_K4 && pg.page == PG_SEQ) {
        seq_knob(k - EN_K1, e);
        return 1;
    }
    if (k >= EN_K1 && k <= EN_K4) {
        int32_t id = p->knob[k - EN_K1];
        if (id >= 0)
            knob_turn((uint32_t)id, e);
        return 1;
    }
    if (k == EN_SELECT || k == EN_ALGO) {
        if (pg.page == PG_PLAY) {
            if (k == EN_SELECT) {
                pg.view = (uint8_t)(((int32_t)pg.view + e % 3 + 3) % 3);
                ui.redraw = 1;
            } else {
                palette_step(e);
            }
            return 1;
        }
        if (pg.page == PG_MATRIX && k == EN_SELECT) {   /* the slot */
            char t[12], n[4];
            pg.slot = (uint32_t)(((int32_t)pg.slot + e % (int32_t)SPLFM_MOD_SLOTS + (int32_t)SPLFM_MOD_SLOTS) %
                                 (int32_t)SPLFM_MOD_SLOTS);
            ui.redraw = 1;
            if (ann_on()) {
                t[0] = 0;
                text_cat(t, "SLOT ");
                int_text((int32_t)pg.slot + 1, n);
                text_cat(t, n);
                ann_say(t, 0, ANN_NOW);
            }
            return 1;
        }
        if (p->chip[k == EN_ALGO] >= 0) {
            uint32_t id = (uint32_t)p->chip[k == EN_ALGO];
            if (SPLFM_PARAMS[id].step > 0.0f)
                chip_turn(id, e);
            else
                knob_turn(id, e);        /* (a continuous one: MOD ENV's AMOUNT) */
        }
        return 1;
    }
    return 0;
}
