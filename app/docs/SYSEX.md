# SPLFM-MINI1 SysEx

SPLFM-MINI1 talks to a computer over **USB MIDI SysEx**. With it, the SPLNTR Lab (`/lab` on splntr-microtools.com),
or any librarian, can read and write the sound that's playing and the 128 user slots. This page is the protocol.
The code is `app/sysex.c`, and `app/tests/sysex.txt` checks every command.

## Frames

```
F0 7D 53 46 02  cmd  payload…  cs  F7
```

| Bytes | Meaning |
|---|---|
| `7D` | The non-commercial manufacturer ID. |
| `53 46` | "SF": SPLFM. |
| `02` | Protocol 2: patches are splfm patch v2. |
| `cmd` | The command (below). |
| `cs` | The checksum: the sum of `cmd` and every payload byte, `& 0x7F`. |

All bytes between `F0` and `F7` are 7-bit. A frame is at most 640 bytes, and the largest (a patch) is about 320.

**Values in the payload:**
- **Numbers up to 16383** are two bytes: low 7 bits, then high 7 bits.
- **A slot** is 0–127: U1-01 is 0, and U8-16 is 127 (bank × 16 + slot − 1). `7F 7F` means the sound playing now.
- **A preset** uses the FM-1's own numbers: 0 to 127 for the factory library (bank × 16 + sound: 0 is B1-01, 18 is B2-03), and 128 + slot for a user slot.
- **A name** is 15 bytes of ASCII, 0x20–0x7E, padded with 0.

## The patch: splfm patch v2

```
slot (2)  name (15)  count (2)  value × count (3 each)  [01  block (26 × 2)]
```

- **Count:** how many parameters follow (95 in this build).
- **Each value** is the parameter's position across its range as 16 bits (0 = min, 65535 = max), sent as three bytes:
  bits 0–6, then bits 7–13, then bits 14–15.
- **Parameter order:** the core's `SPLFM_PARAMS` order. The first 24 are the Lab's parameters. New parameters are
  only ever added at the end.
  - A patch with fewer values than this build loads with the missing parameters at their defaults.
  - Values past the parameters this build knows are ignored.
- **Ranges:** stepped parameters (switches, modes) come back exactly; the rest within 1/65535 of their range. A value
  read and sent back unchanged keeps the same 16 bits.
- **Table:** `tools/params_json.c` prints the parameter table (ids, ranges, defaults) as JSON.
- **Global settings:** tempo, swing, the arp's settings, the MIDI channel, the scale, the root and the clock are the
  FM-1's settings, not the sound's. A patch carries them at their defaults, and loading a patch doesn't change them,
  unless it has a pattern block.

### The pattern block (SEQ/ARP sounds)

A patch may end with `01` and a pattern block: 26 bytes, each sent as two bytes (bits 0–6, then bit 7). The FM-1
adds one when the sound was saved, or is asked for, while the pattern was playing or the arp was on. Loading a patch
with a block puts all of it back; a patch without one leaves the pattern, tempo and arp as they are.

| Byte | What |
|---|---|
| 0 | bit 0: 1 (a block); bits 1–2: the arp, 0 off, 1 on, 2 latch |
| 1 | the pattern's length, 1–16 |
| 2–3 | its accents, bit *i* step *i* (low byte first) |
| 4–19 | each step's note, MIDI 0–127, or −1 (0xFF) a rest |
| 20 | BPM, 40–240 |
| 21 | swing, 0–50 (%) |
| 22 | arp mode (bits 0–1: UP, DOWN, UP-DN, RAND), rate (bits 2–4: 1/4, 1/8, 1/8T, 1/16, 1/16T, 1/32), octaves − 1 (bits 5–6) |
| 23 | arp gate, 5–100 (%) |
| 24 | the key the pattern is in: scale, 0–5 (MIN, PENT, MAJ, DOR, PHR, CHROM) |
| 25 | and root, 0–11 (C … B) |

Bytes 24–25 are the key the pattern is in, for the Lab, which lays the pattern on its pads by them. The FM-1 writes
its own scale and root there, and loading a block doesn't change its scale lock.

The user banks keep the same 26 bytes with each slot (bank format `SPB3`; banks saved as `SPB2` before it load
without blocks).

The FM-1 keeps its user banks in the same format, as does the Lab's share link (`?patch=2.…`, the same bytes as
base64url, a block appended as `01` and its 26 bytes as they are).

## Commands to the FM-1

| cmd | Name | Payload | Reply |
|---|---|---|---|
| `01` | HELLO | none | `41` |
| `02` | GET EDIT | none | `42`: the sound playing |
| `03` | GET SLOT | slot | `42`, or ACK 2 (empty) |
| `04` | GET NAMES | bank (0–7) | `44` |
| `10` | PUT EDIT | a patch (slot `7F 7F`) | ACK. The FM-1 plays it now, as an edit of the preset in use; nothing is saved. |
| `11` | PUT SLOT | a patch | ACK. Saved to the slot (if that slot is playing, it plays the new patch). |
| `12` | RENAME | slot, name | ACK |
| `13` | CLEAR | slot | ACK. The slot is empty (if it was playing, the FM-1 goes to B1-01). |
| `14` | SELECT | preset | ACK. The FM-1 plays that preset or user slot. |
| `15` | OCTAVE | o (the octave + 2: 0..4) | ACK (4: out of range). The keys' octave, from the Lab's OCT; the FM-1 says OCTAVE back. |

## Replies from the FM-1

| cmd | Name | Payload |
|---|---|---|
| `41` | HELLO | protocol (2), parameter count, user slots (128), the preset in use, the version (ASCII, to the end) |
| `42` | PATCH | a patch |
| `43` | CHANGED | the preset in use (2 bytes): unasked, once a HELLO has come, when the sound playing changed on the FM-1 itself (a preset, a knob, the pattern or the arp) and then held still for 200 ms. The Lab follows with GET EDIT. Changes a frame made (PUT EDIT, SELECT, …) send none. |
| `45` | PLAYING | on (1 playing, 0 stopped), step (0..15 the step it plays, 127 none): unasked, once a HELLO has come, when the sequencer starts, stops or steps. The Lab shows the FM-1's playhead from it. |
| `46` | OCTAVE | o (the keys' octave + 2: 0..4 for -2..+2): unasked, once a HELLO has come (and again at each HELLO) and whenever the octave changes. The Lab shows it as OCT o + 1 (OCT 3 = octave 0, the keys from F3). |
| `44` | NAMES | bank, then 16 names |
| `7E` | ACK | the command, a status |

**ACK status:**

| Status | Meaning |
|---|---|
| 0 | Done. |
| 1 | A bad frame: wrong checksum, wrong length, or another protocol. |
| 2 | That slot is empty. |
| 3 | Writing the flash failed. |
| 4 | No such slot or preset. |
| 5 | The bank was saved by a newer build: left untouched. |

## Notes

- **USB only.** SysEx over Bluetooth MIDI isn't supported.
- **Saving keeps the sound going.** The flash is erased in short windows with the audio playing between them, so a
  save (from the FM-1 or over SysEx) doesn't stop the sound.
- **A bank as a file** is its 16 patches as PUT SLOT frames in a `.syx` file. Any SysEx tool can send it back.

## Linked: the FM-1's notes

Once a HELLO has come, the FM-1 sends the notes its arp and its sequencer play as MIDI notes on USB (its MIDI
channel; the arp's at velocity 100, the sequencer's 127 accented and 92 not), as it always sends its keys' notes. With
the arp on, the keys' own notes are not sent: the arp's are, so a listener hears the arp once. The Lab plays them: one
player (the FM-1's), heard on both.

Notes that come in over MIDI (the Lab's keys while linked, a DAW's) light the FM-1's keys they fall on, as its own
keys, its arp and its sequencer do.
