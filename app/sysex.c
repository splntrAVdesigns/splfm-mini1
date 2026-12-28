/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 SPLNTR (splntrAVdesigns) */
/* SPLFM-MINI1's SysEx (F3): the Lab and any librarian read and write the sound playing and the 128 user slots over
 * USB. Frames (app_sysex: the bytes between F0 and F7; docs/SYSEX.md has the whole of it):
 *
 *   F0 7D 53 46 02 cmd payload.. cs F7     7D: the non-commercial manufacturer ID; 53 46: "SF"; 02: protocol 2
 *                                          (splfm patch v2); cs: the sum of cmd and the payload, & 0x7F
 *
 * To the FM-1:  01 HELLO · 02 GET EDIT · 03 GET SLOT s · 04 GET NAMES b · 10 PUT EDIT patch · 11 PUT SLOT patch ·
 *               12 RENAME s name · 13 CLEAR s · 14 SELECT p · 15 OCTAVE o (the keys' octave: o 0..4 for -2..+2)
 * From it:      41 HELLO (proto, parameters, slots, version) · 42 PATCH · 44 NAMES b 16 names · 7E ACK cmd status ·
 *               43 CHANGED p: unasked, once a HELLO has come, when the sound playing changed on the FM-1 (a preset, a
 *               knob, the pattern or the arp) and then held still for 200 ms: the Lab follows with GET EDIT. Changes a
 *               frame made (PUT EDIT, SELECT, ...) send none ·
 *               45 PLAYING on step: unasked, once a HELLO has come, when the sequencer starts, stops or steps (on: 1
 *               playing, 0 stopped; step: the step it plays, 0..15, 127 none). Linked, the arp's and the sequencer's
 *               notes go out as MIDI notes too (gen_out, app.c), and with the arp on the keys' own notes do not ·
 *               46 OCTAVE o: unasked, once a HELLO has come and whenever the keys' octave changes (o as for 15)
 *
 * s: a slot 0..127 as two 7-bit bytes (lo, hi); 0x7F 0x7F the sound playing ("edit"). p: a preset, set.preset's
 * numbers (0..127 the library's: bank * 16 + sound; 128..255 the user's) as lo, hi. A name: 15 bytes of ASCII 0x20..0x7E (0: the end).
 * A patch: s, name, the parameter count (lo, hi), then each parameter's 16 bits as three 7-bit bytes (bits 0-6,
 * 7-13, 14-15): splfm patch v2 (bank.c), its values across each parameter's range by its SPLFM_PARAMS index; then,
 * for a SEQ/ARP sound (F3 part 3), its pattern block: 0x01 and the block's 26 bytes (sqb_t, app.c) as two 7-bit bytes
 * each (bits 0-6, bit 7). Without it, a patch leaves the pattern, tempo and arp as they are.
 * ACK status: 0 done, 1 a bad frame, 2 an empty slot, 3 the flash failed, 4 no such slot or preset, 5 a newer
 * build's bank.
 *
 * Part of app.c's unity build (after bank.c and ui.c). Main loop. */

#define SX_PROTO 2u
enum { SX_HELLO = 0x01, SX_GET_EDIT = 0x02, SX_GET_SLOT = 0x03, SX_GET_NAMES = 0x04, SX_PUT_EDIT = 0x10,
       SX_PUT_SLOT = 0x11, SX_RENAME = 0x12, SX_CLEAR = 0x13, SX_SELECT = 0x14, SX_OCTAVE = 0x15,
       SX_R_HELLO = 0x41, SX_R_PATCH = 0x42, SX_R_CHANGED = 0x43, SX_R_NAMES = 0x44, SX_R_PLAYING = 0x45, SX_R_OCTAVE = 0x46,
       SX_ACK = 0x7E };
enum { SX_OK, SX_BAD, SX_EMPTY, SX_FLASH, SX_RANGE, SX_NEWER };
#define SX_EDIT 0x3FFFu                  /* the slot number for the sound playing (0x7F 0x7F) */
#define SX_NAME 15u
#define SX_MAX 640u                      /* APP_SYSEX's frames */

static uint8_t sx_out[SX_MAX];
static uint32_t sx_n;
static uint8_t sx_hello;                 /* a HELLO came: sx_poll says the octave again */
static uint8_t sx_quiet;                 /* a frame changed the sound: the next look takes it as said */

static void sx_begin(uint32_t cmd)
{
    sx_out[0] = 0xF0, sx_out[1] = 0x7D, sx_out[2] = 0x53, sx_out[3] = 0x46, sx_out[4] = SX_PROTO;
    sx_out[5] = (uint8_t)cmd;
    sx_n = 6;
}
static void sx_byte(uint32_t b)
{
    if (sx_n < SX_MAX - 2u)
        sx_out[sx_n++] = (uint8_t)(b & 0x7Fu);
}
static void sx_14(uint32_t v) { sx_byte(v), sx_byte(v >> 7); }
static void sx_name(const char *s)
{
    uint32_t i, end = 0;
    for (i = 0; i < SX_NAME; i++) {
        uint32_t c = end ? 0u : (uint8_t)s[i];
        end |= c == 0;
        sx_byte(c >= 0x20u && c < 0x7Fu ? c : 0u);
    }
}
static void sx_send(void)
{
    uint32_t i, cs = 0;
    for (i = 5; i < sx_n; i++)
        cs += sx_out[i];
    sx_out[sx_n++] = (uint8_t)(cs & 0x7Fu);
    sx_out[sx_n++] = 0xF7;
    plat_sysex_send(sx_out, sx_n);
}
static void sx_ack(uint32_t cmd, uint32_t status)
{
    sx_begin(SX_ACK);
    sx_byte(cmd);
    sx_byte(status);
    sx_send();
}
static void sx_patch(uint32_t slot, const char *name, const float *v, const sqb_t *sq)   /* a PATCH reply */
{
    uint32_t i;
    sx_begin(SX_R_PATCH);
    sx_14(slot);
    sx_name(name);
    sx_14(SPLFM_NPARAM);
    for (i = 0; i < SPLFM_NPARAM; i++) {
        uint32_t q = pv2_q(i, v[i]);
        sx_byte(q), sx_byte(q >> 7), sx_byte(q >> 14);
    }
    if (sq && (sq->b[0] & 1u)) {
        sx_byte(1);
        for (i = 0; i < SQB_LEN; i++)
            sx_byte(sq->b[i]), sx_byte(sq->b[i] >> 7);
    }
    sx_send();
}

/* a patch in a frame (from d: s, name, count, the values, maybe a pattern block) into v, name and sq (b[0] bit 0
 * clear: none); its slot, or -1 a bad one */
static int32_t sx_read_patch(const uint8_t *d, uint32_t n, float *v, char *name, sqb_t *sq)
{
    uint32_t i, slot, np, base;
    if (n < 2u + SX_NAME + 2u)
        return -1;
    slot = d[0] | (uint32_t)d[1] << 7;
    for (i = 0; i < SX_NAME; i++)
        name[i] = d[2 + i] >= 0x20u && d[2 + i] < 0x7Fu ? (char)d[2 + i] : 0;
    name[SX_NAME] = 0;
    for (i = 0; i < SX_NAME && name[i]; i++)   /* (past the first 0: nothing) */
        ;
    for (; i < SX_NAME; i++)
        name[i] = 0;
    np = d[2 + SX_NAME] | (uint32_t)d[3 + SX_NAME] << 7;
    base = 4u + SX_NAME + 3u * np;
    if (np < 1u || np > 111u || !(n == base || (n == base + 1u + 2u * SQB_LEN && d[base] == 1u)))
        return -1;
    for (i = 0; i < SQB_LEN; i++)
        sq->b[i] = n == base ? 0u : (uint8_t)(d[base + 1u + 2u * i] | (d[base + 2u + 2u * i] & 1u) << 7);
    if (!(sq->b[0] & 1u))
        for (i = 0; i < SQB_LEN; i++)
            sq->b[i] = 0;
    for (i = 0; i < SPLFM_NPARAM; i++) {   /* (parameters past the count: their defaults; past ours: not read) */
        const uint8_t *q = d + 4 + SX_NAME + 3u * i;
        v[i] = i < np ? pv2_v(i, (uint16_t)(q[0] | q[1] << 7 | (q[2] & 3u) << 14)) : SPLFM_PARAMS[i].def;
    }
    return (int32_t)slot;
}


/* the sound playing as values: the pages' (the global settings at their defaults: not a patch's) */
static void edit_values(float *v)
{
    uint32_t i;
    for (i = 0; i < SPLFM_NPARAM; i++)
        v[i] = is_global(i) ? SPLFM_PARAMS[i].def : pg.p[i];
}

/* a sound to play now, as an edit of the preset in use (PUT EDIT): to the engine through a buffer, to the pages;
 * its pattern block, if it has one, puts its pattern, tempo and arp back */
static void edit_play(const float *v, const char *name, const sqb_t *sq)
{
    uint32_t next = (user_cur + 1u) & 3u, i;
    for (i = 0; i < SPLFM_NPARAM; i++)
        user_v[next][i] = v[i];
    sq_apply(sq);
    ev_post(SEV_PATCH, 0, next);
    for (i = 0; i < SPLFM_NPARAM; i++)
        pg.p[i] = is_global(i) ? global_get(i) : v[i];
    for (i = 0; i + 1u < PV2_NAME; i++)
        edit_name[i] = name[i];
    edit_name[PV2_NAME - 1u] = 0;
    ui.redraw = 1;
}

/* the sound playing's signature (the pages' values, the preset, the arp, the pattern and the tempo): a change of it
 * is what CHANGED says */
static uint32_t sx_sig(void)
{
    uint32_t h = 2166136261u, i, k;
    for (i = 0; i < SPLFM_NPARAM; i++) {
        union { float f; uint32_t u; } c;
        c.f = pg.p[i];
        for (k = 0; k < 4u; k++)
            h = (h ^ (c.u >> (8u * k) & 0xFFu)) * 16777619u;
    }
    h = (h ^ set.preset) * 16777619u, h = (h ^ ui.arp) * 16777619u, h = (h ^ set.bpm) * 16777619u;
    h = (h ^ set.seq_len) * 16777619u, h = (h ^ set.seq_acc) * 16777619u;
    for (i = 0; i < SPLFM_STEPS; i++)
        h = (h ^ (uint8_t)set.seq_note[i]) * 16777619u;
    return h;
}
static void sx_poll(uint32_t now)        /* main loop, each frame: CHANGED once a change has held still 200 ms */
{
    static uint32_t sent, seen, at;
    uint32_t h;
    static int32_t pl_step = -2, oct_sent = 99;
    static uint32_t pl_on;
    int32_t st;
    uint32_t on;
    if (!sx_linked)
        return;
    if (sx_hello)                        /* (a HELLO: the octave said again) */
        sx_hello = 0, oct_sent = 99;
    if (set.octave != oct_sent) {        /* OCTAVE: the keys' octave, at the link and as it changes */
        oct_sent = set.octave;
        sx_begin(SX_R_OCTAVE);
        sx_byte((uint32_t)(set.octave + 2));
        sx_send();
    }
    on = syn.sq.on != 0, st = on ? syn.sq.shown : -1;   /* PLAYING: the sequencer's state as it changes */
    if (on != pl_on || st != pl_step) {
        pl_on = on, pl_step = st;
        sx_begin(SX_R_PLAYING);
        sx_byte(on);
        sx_byte(st >= 0 && st < 16 ? (uint32_t)st : 127u);
        sx_send();
    }
    h = sx_sig();
    if (sx_quiet) {
        sx_quiet = 0;
        sent = seen = h;
        return;
    }
    if (h != seen)
        seen = h, at = now;
    else if (h != sent && now - at >= 200u) {
        sent = h;
        sx_begin(SX_R_CHANGED);
        sx_14(set.preset);
        sx_send();
    }
}

int app_sysex(const uint8_t *p, uint32_t n)   /* main loop: a frame from USB (between F0 and F7) */
{
    uint32_t cmd, i, cs = 0, slot;
    const uint8_t *d;
    if (n < 6u || p[0] != 0x7Du || p[1] != 0x53u || p[2] != 0x46u)
        return 0;                        /* not ours */
    if (p[3] != SX_PROTO) {
        sx_ack(p[4], SX_BAD);
        return 1;
    }
    cmd = p[4];
    for (i = 4; i + 1u < n; i++)
        cs += p[i];
    if ((cs & 0x7Fu) != p[n - 1u]) {
        sx_ack(cmd, SX_BAD);
        return 1;
    }
    d = p + 5;
    n -= 6u;                             /* (the payload) */
    slot = n >= 2u ? (d[0] | (uint32_t)d[1] << 7) : 0u;
    switch (cmd) {
    case SX_HELLO: {
        sx_linked = 1, sx_hello = 1;
        static const char V[] =
#ifdef APP_VERSION
            APP_VERSION;
#else
            "DEV";
#endif
        sx_begin(SX_R_HELLO);
        sx_byte(SX_PROTO);
        sx_14(SPLFM_NPARAM);
        sx_14(NUSER);
        sx_14(set.preset);
        for (i = 0; V[i] && i < 16u; i++)
            sx_byte((uint8_t)V[i]);
        sx_send();
        return 1;
    }
    case SX_GET_EDIT: {
        float v[SPLFM_NPARAM];
        sqb_t sq;
        edit_values(v);
        sq_capture(&sq);                 /* (a pattern playing or the arp on: with them) */
        sx_patch(SX_EDIT, edit_name_now(), v, &sq);
        return 1;
    }
    case SX_GET_SLOT: {
        float v[SPLFM_NPARAM];
        if (n != 2u || slot >= NUSER)
            sx_ack(cmd, n != 2u ? SX_BAD : SX_RANGE);
        else if (!user_load(slot, v, &user_sq))
            sx_ack(cmd, SX_EMPTY);
        else
            sx_patch(slot, user_name[slot], v, &user_sq);
        return 1;
    }
    case SX_GET_NAMES:
        if (n != 1u || d[0] >= NBANKS) {
            sx_ack(cmd, n != 1u ? SX_BAD : SX_RANGE);
            return 1;
        }
        sx_begin(SX_R_NAMES);
        sx_byte(d[0]);
        for (i = 0; i < BANK_SLOTS; i++)
            sx_name(user_name[d[0] * BANK_SLOTS + i]);
        sx_send();
        return 1;
    case SX_PUT_EDIT:
    case SX_PUT_SLOT: {
        float v[SPLFM_NPARAM];
        char name[PV2_NAME];
        sqb_t sq;
        int32_t s = sx_read_patch(d, n, v, name, &sq);
        if (s < 0) {
            sx_ack(cmd, SX_BAD);
            return 1;
        }
        if (cmd == SX_PUT_EDIT) {
            edit_play(v, name[0] ? name : preset_name(set.preset), &sq);
            sx_quiet = 1;                /* (a change the Lab made: it knows; no CHANGED for it) */
            app_say("FROM THE LAB", "");
            sx_ack(cmd, SX_OK);
            return 1;
        }
        if ((uint32_t)s >= NUSER) {
            sx_ack(cmd, SX_RANGE);
            return 1;
        }
        if (!name[0])
            name[0] = 'U', name[1] = 0;
        {
            int r = user_save((uint32_t)s, name, v, &sq);
            sx_ack(cmd, r == 0 ? SX_OK : r == -1 ? SX_NEWER : SX_FLASH);
            if (r == 0 && set.preset == USER_BASE + (uint32_t)s)   /* the slot playing: it plays the new patch */
                preset_select(set.preset), sx_quiet = 1;
            ui.redraw = 1;
        }
        return 1;
    }
    case SX_RENAME: {
        float v[SPLFM_NPARAM];
        char name[PV2_NAME];
        if (n != 2u + SX_NAME || slot >= NUSER) {
            sx_ack(cmd, n != 2u + SX_NAME ? SX_BAD : SX_RANGE);
            return 1;
        }
        for (i = 0; i < SX_NAME; i++)
            name[i] = d[2 + i] >= 0x20u && d[2 + i] < 0x7Fu ? (char)d[2 + i] : 0;
        name[SX_NAME] = 0;
        if (!name[0] || !user_load(slot, v, &user_sq)) {
            sx_ack(cmd, !name[0] ? SX_BAD : SX_EMPTY);
            return 1;
        }
        {
            int r = user_save(slot, name, v, &user_sq);   /* (its pattern block kept) */
            sx_ack(cmd, r == 0 ? SX_OK : r == -1 ? SX_NEWER : SX_FLASH);
        }
        ui.redraw = 1;
        return 1;
    }
    case SX_CLEAR: {
        int r;
        if (n != 2u || slot >= NUSER) {
            sx_ack(cmd, n != 2u ? SX_BAD : SX_RANGE);
            return 1;
        }
        r = user_clear(slot);
        sx_ack(cmd, r == 0 ? SX_OK : r == -1 ? SX_NEWER : SX_FLASH);
        if (r == 0 && set.preset == USER_BASE + slot) {   /* the slot playing: the first factory preset */
            ui.redraw = 1;
            preset_select(0);
            sx_quiet = 1;
        }
        ui.redraw = 1;
        return 1;
    }
    case SX_OCTAVE:                      /* the keys' octave, from the Lab's (OCT) */
        if (n != 1u || d[0] > 4u) {
            sx_ack(cmd, n != 1u ? SX_BAD : SX_RANGE);
            return 1;
        }
        octave_step((int32_t)d[0] - 2 - set.octave);
        sx_ack(cmd, SX_OK);
        return 1;
    case SX_SELECT:
        if (n != 2u || !(slot < NPRE || (slot >= USER_BASE && slot < USER_BASE + NUSER && user_used(slot - USER_BASE)))) {
            sx_ack(cmd, n != 2u ? SX_BAD : SX_RANGE);
            return 1;
        }
        preset_select(slot);
        sx_quiet = 1;
        sx_ack(cmd, SX_OK);
        return 1;
    }
    sx_ack(cmd, SX_BAD);
    return 1;
}
