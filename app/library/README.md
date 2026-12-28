# SPLFM-MINI1 factory library

128 sounds, 8 banks of 16 (F3 part 3, decided Dec 27–28, 2026):

| Bank | Title | Status |
|---|---|---|
| 1 | BASS | `bank1.json`, approved (Dec 28) |
| 2 | LEAD | `bank2.json`, approved (Dec 28); WT POS movement added after |
| 3 | PAD | `bank3.json`, approved (Dec 28) |
| 4 | KEYS/PLUCK | `bank4.json`, approved (Dec 28) |
| 5 | SEQ/ARP | `bank5.json`, approved (Dec 28): 10 SEQ sounds (PLAY) and 6 ARP sounds (latched), each with its pattern, tempo and arp ("seq") |
| 6 | FX/ATMOS | `bank6.json`, approved (Dec 28) |
| 7 | EXPERIMENTAL | `bank7.json`, approved (Dec 28) |
| 8 | CLASSICS + INIT | `bank8.json`, approved (Dec 28): the Lab's 5 sounds not in bank 1, reworked, and 11 Init templates (Blang: option B) |

## Workflow

1. A bank is designed here as `bankN.json` and checked by `tests/library/check.mjs` (part of `tests/run_tests.sh`):
   valid ids and ranges, names, and a render through the core's WebAssembly build (the FM-1's code, FX and
   limiter included), a phrase and a held chord, that must be finite, not silent, off the limiter, and within 6 dB of the
   bank's other sounds.
2. The site copies the bank into the Lab (`npm run sync:splfm-lib` in splntr-web), where it is auditioned in the
   preset menu's bank tabs. The Lab's C engine plays the FM-1's whole FX chain, so it sounds as the FM-1 will.
3. Notes from the audition are tuned here; the bank is merged.
4. **On the FM-1 (all 8 approved Dec 28):** `python3 tools/gen_library.py CORE_PARAMS_JSON` writes
   `app/library_data.h` (each sound's values that differ from the defaults, as floats, exactly what the Lab plays; bank
   5's pattern blocks; ~18 KB of flash). `tests/run_tests.sh` checks it is up to date. The library is the FM-1's
   factory presets: set.preset 0..127 is bank × 16 + sound, shown `B1-03 ACID LINE` (the FM-1's font has no `·`).
   Settings saved before the library have their old factory number mapped (the Lab's ten and the three templates:
   `LIB_OLD`).
   **Choosing a bank (Blang, Dec 28):** GLO a third time (GLOBAL → ARP → BANKS) opens BANKS, listing B1 … B8 and
   the user banks U1–U8 (one with no sound dim, and passed over); PRESET picks a bank and its first sound plays; GLO
   again or HOME leaves. PRESET then steps through the bank in use, wrapping at the end (a user bank: its filled
   slots).

## Format

```json
{ "bank": 1, "title": "BASS", "presets": [
  { "name": "ACID LINE", "note": "what it is, for the audition", "p": { "cutoff": 320, "res": 0.78 } } ] }
```

- `p` holds only the values that differ from the core's defaults, by parameter id (`SPLFM_PARAMS` in
  `app/core/splfm_core.c`; `tools/params_json.c` prints the table). Everything else is the default.
- Stepped parameters (ratio, table, filterType, the syncs, menvDest…) are whole numbers: the index of the choice.
- Globals are never part of a sound: bpm, swing, arpMode, arpRate, arpOct, arpGate, midiCh, scale, root, sync.
- Names: up to 15 ASCII characters, unique across the library, in capitals as the FM-1 shows them.
- A SEQ/ARP sound (bank 5) also has `"seq"`, its pattern block (app/docs/SYSEX.md): `notes` (16 MIDI notes, -1 a
  rest), `acc` (16 of `x` accented / `.`), `bpm`, `swing` (%), `arp` (0: a SEQ sound, the pattern plays with PLAY;
  1 on, 2 latch: an ARP sound, hold or tap a chord), `arpMode`, `arpRate`, `arpOct`, `arpGate` (%), and `scale` and
  `root`, the key the pattern is in: every note must be one of that key's 8 (some octave), as the Lab's pads play it.
  Loading the sound puts all of it back.
