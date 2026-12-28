# SPLFM-MINI1 factory library

128 sounds, 8 banks of 16 (F3 part 3, decided Dec 27–28, 2026):

| Bank | Title | Status |
|---|---|---|
| 1 | BASS | `bank1.json`, approved (Dec 28) |
| 2 | LEAD | `bank2.json`, approved (Dec 28); WT POS movement added after |
| 3 | PAD | `bank3.json`, approved (Dec 28) |
| 4 | KEYS/PLUCK | `bank4.json`, approved (Dec 28) |
| 5 | SEQ/ARP | `bank5.json`, in audition: 10 SEQ sounds (PLAY) and 6 ARP sounds (latched), each with its pattern, tempo and arp ("seq") |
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
4. When all 8 banks are approved, the firmware takes the library (one table in splfm patch v2, ~26 KB of flash),
   PRESET shows `B1·03 ACID LINE`, and the old factory numbers map to the new ones.
   **Choosing a bank on the FM-1 (Blang, Dec 28):** a BANKS screen: HOME on the Play view opens it, listing B1 BASS …
   B8 and the user banks U1–U8; PRESET picks a bank, HOME or any page goes back. PRESET then steps through that
   bank's 16 sounds, wrapping at the end.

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
