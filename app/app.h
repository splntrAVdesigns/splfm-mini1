/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Charles Vestal
 * Copyright (C) 2026 SPLNTR (splntrAVdesigns) */
/* SPLFM for the FM-1: started from fm1-base's template (Phase F1, "SPLFM hello"); the SPLFM engine (core/,
 * splfm-core) plays since Phase F2a. The platform contract below stays the same.
 * This header is the app's half of the contract with the platform (device/unity.c, host/plat_host.c). */
#pragma once
#include <stdint.h>
#include "plat.h"

#define APP_NAME "SPLFM-MINI1"
#define APP_SPLASH_RGB RGB(34, 211, 238)   /* SPLNTR cyan #22D3EE */
#define APP_SPLASH                        /* app_splash: the boot screen is the intro's first frame (app.c) */
void app_splash(void);
#define APP_BLOCK 256u                   /* frames per audio block: 5.8 ms at 44.1 kHz */
#define APP_TOUCH                        /* velocity and pressure from the keys (lib/touch.h) */
#define APP_SYSEX                        /* app_sysex: the Lab's and librarians' SysEx (app/sysex.c, docs/SYSEX.md) */
int app_sysex(const uint8_t *p, uint32_t n);
#define FM1B_ERASE_SLICED 1              /* a flash erase in ~1 ms windows, the sound playing between them (a save does
                                          * not pause the sound; plat_flash_held counts a part that can't) */
#define APP_TICK                         /* app_tick: MIDI clock out to Bluetooth */
void app_tick(void);
#define APP_TICK_FAST                    /* app_tick_fast: MIDI clock out, on time (10 kHz) */
void app_tick_fast(void);
#define APP_BTDEV                        /* Bluetooth MIDI devices (lib/btdev.h) */
#define APP_BLE_AT_BOOT (!splfm_ble_off())   /* Bluetooth at power-on: as the player left it (REC held) */
int splfm_ble_off(void);
#define APP_REDRAW                       /* app_redraw: the screen mirror lost a part, draw the whole screen again (app.c) */
void app_redraw(void);

/* the store: the app's objects, the panel calibration (the platform's) and Bluetooth's address and pairing among
 * them, and their flash offsets */
enum { OBJ_SETTINGS, OBJ_PANEL, OBJ_BLE, OBJ_BANK0, OBJ_NOBJ = OBJ_BANK0 + 8 };
/* the user banks (app/bank.c): 8 objects of 16 patches, 0xC0000 .. 0xCFFFF in the data area */
#define APP_STORE_MAP {0xFC000u, 0xDC000u, 0xDE000u, 0xC0000u, 0xC2000u, 0xC4000u, 0xC6000u, 0xC8000u, 0xCA000u, \
                       0xCC000u, 0xCE000u}

/* the objects a computer may keep as files (fm1.toml companion = true: web/companion, tools/fm1_companion.py): object,
 * kind, what it may do, the file's name. Never OBJ_PANEL (the unit's own) or OBJ_BLE (this FM-1's pairings) */
#define APP_FILE_OBJS {{OBJ_SETTINGS, PLAT_FK_SETTINGS, PLAT_FF_READ | PLAT_FF_WRITE, "settings"}, \
    {OBJ_BANK0 + 0, PLAT_FK_BANK, PLAT_FF_READ | PLAT_FF_WRITE, "bank1"}, \
    {OBJ_BANK0 + 1, PLAT_FK_BANK, PLAT_FF_READ | PLAT_FF_WRITE, "bank2"}, \
    {OBJ_BANK0 + 2, PLAT_FK_BANK, PLAT_FF_READ | PLAT_FF_WRITE, "bank3"}, \
    {OBJ_BANK0 + 3, PLAT_FK_BANK, PLAT_FF_READ | PLAT_FF_WRITE, "bank4"}, \
    {OBJ_BANK0 + 4, PLAT_FK_BANK, PLAT_FF_READ | PLAT_FF_WRITE, "bank5"}, \
    {OBJ_BANK0 + 5, PLAT_FK_BANK, PLAT_FF_READ | PLAT_FF_WRITE, "bank6"}, \
    {OBJ_BANK0 + 6, PLAT_FK_BANK, PLAT_FF_READ | PLAT_FF_WRITE, "bank7"}, \
    {OBJ_BANK0 + 7, PLAT_FK_BANK, PLAT_FF_READ | PLAT_FF_WRITE, "bank8"}}
int app_file_busy(void);                 /* 1: no file written now (playing) */
void app_file_changed(uint32_t obj);     /* the computer wrote obj: load it again */

/* the contract: the platform calls these */
void app_init(void);                     /* boot: the engine, then the saved settings (or defaults) */
void app_render(int32_t *lr, uint32_t n, uint32_t master_q12);   /* audio interrupt: n stereo frames, 24-bit */
void app_panic(void);                    /* silence now (before an update rewrites the flash) */
void app_ui_init(void);                  /* the first screen, after the splash */
void app_frame(void);                    /* the UI: input and a redraw, about 60 times a second */
void app_input_only(void);               /* between frames: input only */
void app_say(const char *a, const char *b);   /* a short message on the screen and to a screen reader */

/* the host simulator's checks (host/plat_host.c "expect"): octave, preset, note (-1 none), dirty, turnsN */
#define APP_HOST_EXPECT
#define APP_HOST_CMD                     /* (the simulator: bank_spb2, app.c) */
int app_expect(const char *what, int *got);
