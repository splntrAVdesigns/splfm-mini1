/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 SPLNTR (splntrAVdesigns) */
/* SPLFM-MINI1's user banks (F3): 128 slots for the player's own patches, 8 banks of 16, each bank one store object
 * (OBJ_BANK0 + b: A/B sectors in the data area, torn-write safe), so a power cut never loses more than the save it
 * cut. A patch here is splfm patch v2 (the format the SysEx dump and the Lab's share links use too, F3 part 2):
 * its name, then every parameter as 16 bits across the parameter's range, by its index in SPLFM_PARAMS (an index
 * keeps its meaning from release to release: new parameters only ever come at the end, and a patch with fewer takes
 * their defaults). A stepped parameter keeps its exact value; any other comes back within 1/65535 of its range.
 *
 * A slot may also carry a pattern block (F3 part 3, SEQ/ARP sounds: "SPB3"): the sequencer's pattern, the tempo and
 * swing, the arp's settings and state, the scale and root, as SAVE found them while the pattern played or the arp was
 * on. Loading such a patch puts them back; a patch without one leaves them as they are. Banks saved before ("SPB2")
 * are read, their slots without a block.
 *
 * In RAM: each slot's name (2 KB), for the screen and browsing; a bank is read from the flash when a patch in it is
 * loaded or saved (3.7 KB, one at a time). Main loop only.
 *
 * Part of app.c's unity build (included before ui.c). */

#define PV2_MAX 98u                      /* the most parameters a slot holds (a bank still fits a store object) */
#define BANK_MAGIC 0x33425053u           /* "SPB3": a bank of splfm patch v2, each slot with room for a pattern block */
#define BANK_MAGIC2 0x32425053u          /* "SPB2": part 1's, no pattern blocks (read) */

/* (the pattern block, sqb_t: app.c) */
typedef struct {
    char name[PV2_NAME];
    uint16_t q[SPLFM_NPARAM];
    sqb_t sq;                            /* b[0] bit 0 clear: none */
} pv2_t;
typedef struct {
    uint32_t magic;
    uint16_t nparams, slots;             /* the parameters each slot holds (this build's SPLFM_NPARAM when it saved) */
    pv2_t s[BANK_SLOTS];
} bank_t;
_Static_assert(sizeof(bank_t) <= PLAT_STORE_MAX, "a bank must fit a store object");
_Static_assert(SPLFM_NPARAM <= PV2_MAX, "splfm patch v2: more parameters than a bank has room for");
_Static_assert(8u + BANK_SLOTS * (PV2_NAME + 2u * PV2_MAX + SQB_LEN) <= PLAT_STORE_MAX, "PV2_MAX: a bank must fit");
static uint32_t bank_rd_magic;           /* the format bank_buf was read in (bank_unpack makes it this build's) */
static uint32_t slot_bytes(uint32_t magic, uint32_t n) { return PV2_NAME + 2u * n + (magic == BANK_MAGIC ? SQB_LEN : 0u); }

static bank_t bank_buf;                  /* a bank, read or being saved */

static uint16_t pv2_q(uint32_t id, float v)   /* a parameter's value as 16 bits across its range */
{
    const splfm_param_t *d = &SPLFM_PARAMS[id];
    float t = d->max > d->min ? (v - d->min) / (d->max - d->min) : 0.0f;
    t = t < 0 ? 0 : t > 1 ? 1 : t;
    return (uint16_t)(t * 65535.0f + 0.5f);
}
static float pv2_v(uint32_t id, uint16_t q)   /* and back (a stepped one: its whole value) */
{
    const splfm_param_t *d = &SPLFM_PARAMS[id];
    float v = d->min + (float)q * (1.0f / 65535.0f) * (d->max - d->min);
    if (d->step > 0) {                   /* (a stepped one: on its steps) */
        float k = (v - d->min) / d->step;
        v = d->min + (float)(int32_t)(k + 0.5f) * d->step;
    }
    return v < d->min ? d->min : v > d->max ? d->max : v;
}
static void pv2_encode(pv2_t *p, const char *name, const float *v)
{
    uint32_t i;
    for (i = 0; i + 1u < PV2_NAME && name[i]; i++)
        p->name[i] = name[i];
    for (; i < PV2_NAME; i++)
        p->name[i] = 0;
    for (i = 0; i < SPLFM_NPARAM; i++)
        p->q[i] = pv2_q(i, v[i]);
}
static void pv2_decode(const pv2_t *p, uint32_t nparams, float *v)   /* (parameters past nparams: their defaults) */
{
    uint32_t i;
    for (i = 0; i < SPLFM_NPARAM; i++)
        v[i] = i < nparams ? pv2_v(i, p->q[i]) : SPLFM_PARAMS[i].def;
}

static int bank_read(uint32_t b)         /* bank b into bank_buf: 1, or 0 none (empty, as a new FM-1 has it) */
{
    int got = plat_store_load(OBJ_BANK0 + b, &bank_buf, sizeof bank_buf);
    uint32_t i, ours = got >= 8 && (bank_buf.magic == BANK_MAGIC || bank_buf.magic == BANK_MAGIC2);
    if (ours && got >= (int)(8u + PV2_NAME) && bank_buf.slots == BANK_SLOTS && bank_buf.nparams >= 1u &&
        bank_buf.nparams <= SPLFM_NPARAM && got == (int)(8u + BANK_SLOTS * slot_bytes(bank_buf.magic, bank_buf.nparams))) {
        bank_rd_magic = bank_buf.magic;
        return 1;
    }
    if (ours && bank_buf.nparams > SPLFM_NPARAM && bank_buf.nparams <= 111u) {
        /* a newer build's bank (more parameters than this one knows): not read here; its slots kept untouched */
        return -1;
    }
    for (i = 0; i < BANK_SLOTS; i++)
        bank_buf.s[i].name[0] = 0, bank_buf.s[i].sq.b[0] = 0;
    bank_buf.magic = BANK_MAGIC;
    bank_buf.nparams = SPLFM_NPARAM;
    bank_buf.slots = BANK_SLOTS;
    bank_rd_magic = BANK_MAGIC;
    return 0;
}
/* (A bank saved by a build with fewer parameters, or in SPB2, is stored packed at its own count and format; this
 * build re-spaces it to its own when it reads it, and saves in its own.) */
static void bank_unpack(void)
{
    uint32_t n = bank_buf.nparams, i, k, m = bank_rd_magic, sb = slot_bytes(m, n);
    if (n == SPLFM_NPARAM && m == BANK_MAGIC)
        return;
    {                                    /* from the end, so nothing is overwritten before it is moved */
        const uint8_t *src = (const uint8_t *)bank_buf.s;
        for (i = BANK_SLOTS; i-- > 0;) {
            pv2_t t;
            const uint8_t *p = src + i * sb;
            for (k = 0; k < PV2_NAME; k++)
                t.name[k] = (char)p[k];
            for (k = 0; k < SPLFM_NPARAM; k++)
                t.q[k] = k < n ? (uint16_t)(p[PV2_NAME + 2u * k] | p[PV2_NAME + 2u * k + 1u] << 8) : pv2_q(k, SPLFM_PARAMS[k].def);
            for (k = 0; k < SQB_LEN; k++)
                t.sq.b[k] = m == BANK_MAGIC ? p[PV2_NAME + 2u * n + k] : 0u;
            bank_buf.s[i] = t;
        }
    }
    bank_buf.nparams = SPLFM_NPARAM;
    bank_buf.magic = BANK_MAGIC;
    bank_rd_magic = BANK_MAGIC;
}

static void banks_init(void)             /* the names of every slot (boot, and a bank a computer wrote) */
{
    uint32_t b, i, k;
    for (b = 0; b < NBANKS; b++) {
        int r = bank_read(b);
        if (r > 0)
            bank_unpack();
        for (i = 0; i < BANK_SLOTS; i++)
            for (k = 0; k < PV2_NAME; k++)
                user_name[b * BANK_SLOTS + i][k] = r > 0 && k + 1u < PV2_NAME ? bank_buf.s[i].name[k] : 0;
    }
}
static int user_used(uint32_t u) { return u < NUSER && user_name[u][0] != 0; }

/* user slot u's patch into v (and its pattern block into sq, if sq: b[0] bit 0 clear, none); 1 done, 0 empty or
 * unreadable */
static int user_load(uint32_t u, float *v, sqb_t *sq)
{
    if (!user_used(u) || bank_read(u / BANK_SLOTS) <= 0)
        return 0;
    bank_unpack();
    if (!bank_buf.s[u % BANK_SLOTS].name[0])
        return 0;
    pv2_decode(&bank_buf.s[u % BANK_SLOTS], SPLFM_NPARAM, v);
    if (sq)
        *sq = bank_buf.s[u % BANK_SLOTS].sq;
    return 1;
}
/* the patch v (named name; with the pattern block sq, or none: 0) into user slot u: 0 done, < 0 not (the flash, or
 * a newer build's bank) */
static int user_save(uint32_t u, const char *name, const float *v, const sqb_t *sq)
{
    uint32_t b = u / BANK_SLOTS, k;
    int r = bank_read(b);
    if (r < 0)
        return -1;
    if (r > 0)
        bank_unpack();
    pv2_encode(&bank_buf.s[u % BANK_SLOTS], name, v);
    {
        uint32_t i;
        for (i = 0; i < SQB_LEN; i++)
            bank_buf.s[u % BANK_SLOTS].sq.b[i] = sq && (sq->b[0] & 1u) ? sq->b[i] : 0u;
    }
    if (plat_store_save(OBJ_BANK0 + b, &bank_buf, sizeof bank_buf) != 0)
        return -2;
    for (k = 0; k < PV2_NAME; k++)
        user_name[u][k] = bank_buf.s[u % BANK_SLOTS].name[k];
    return 0;
}

/* user slot u emptied: 0 done, < 0 not (as user_save) */
static int user_clear(uint32_t u)
{
    uint32_t b = u / BANK_SLOTS;
    int r = bank_read(b);
    if (r < 0)
        return -1;
    if (r > 0)
        bank_unpack();
    {
        pv2_t *p = &bank_buf.s[u % BANK_SLOTS];
        uint32_t i;
        for (i = 0; i < PV2_NAME; i++)
            p->name[i] = 0;
        for (i = 0; i < SPLFM_NPARAM; i++)
            p->q[i] = 0;
        for (i = 0; i < SQB_LEN; i++)
            p->sq.b[i] = 0;
    }
    if (plat_store_save(OBJ_BANK0 + b, &bank_buf, sizeof bank_buf) != 0)
        return -2;
    user_name[u][0] = 0;
    return 0;
}

/* a name for a patch saved from `from` into slot u: the same (saved over itself), else the name with the next free
 * number ("REESE GROWL 2") when another slot has it */
static void user_name_for(const char *from, uint32_t u, char *out)
{
    char base[PV2_NAME];
    uint32_t n, i, len;
    for (len = 0; len + 1u < PV2_NAME && from[len]; len++)
        base[len] = from[len];
    base[len] = 0;
    for (n = 1; n < 100u; n++) {
        char t[PV2_NAME], d[4];
        uint32_t taken = 0, j;
        t[0] = 0;
        if (n == 1) {
            text_cat(t, base);
        } else {
            uint32_t keep = len > PV2_NAME - 1u - 3u ? PV2_NAME - 1u - 3u : len;   /* (room for " NN") */
            for (j = 0; j < keep; j++)
                t[j] = base[j];
            t[keep] = 0;
            text_cat(t, " ");
            int_text((int32_t)n, d);
            text_cat(t, d);
        }
        for (i = 0; i < NUSER && !taken; i++)
            if (i != u && user_used(i)) {
                for (j = 0; j < PV2_NAME && t[j] == user_name[i][j] && t[j]; j++)
                    ;
                taken = j < PV2_NAME && t[j] == user_name[i][j];
            }
        if (!taken) {
            for (j = 0; j < PV2_NAME; j++)
                out[j] = t[j];
            return;
        }
    }
    for (i = 0; i < PV2_NAME; i++)
        out[i] = base[i];
}

/* "U1-03": a user slot's place (bank 1..8, slot 01..16) */
static void user_tag(uint32_t u, char *t)
{
    t[0] = 'U';
    t[1] = (char)('1' + u / BANK_SLOTS);
    t[2] = '-';
    t[3] = (char)('0' + (u % BANK_SLOTS + 1u) / 10u);
    t[4] = (char)('0' + (u % BANK_SLOTS + 1u) % 10u);
    t[5] = 0;
}
