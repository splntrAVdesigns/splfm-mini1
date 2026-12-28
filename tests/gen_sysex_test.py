#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
# Writes app/tests/sysex.txt: the SysEx protocol (app/sysex.c, docs/SYSEX.md) as the Lab uses it, each request with
# the answer it must get. The frames are built here from the core's parameter table (app/core/splfm_core.c), so the
# test follows the table as it grows. Run it again after a parameter is added:
#   python3 tests/gen_sysex_test.py
import struct
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
import json
import subprocess
import tempfile

with tempfile.TemporaryDirectory() as tmp:  # the table as the core has it (tools/params_json.c)
    exe = f"{tmp}/params_json"
    subprocess.run(["cc", "-std=c99", f"-I{ROOT}/app/core", f"-I{ROOT}/base/include", f"{ROOT}/tools/params_json.c", f"{ROOT}/app/core/splfm_core.c",
                    f"{ROOT}/app/core/splfm_presets.c", "-lm", "-o", exe], check=True)
    PARAMS = [(p["id"], p["min"], p["max"], p["def"], p["step"])
              for p in json.loads(subprocess.run([exe], check=True, capture_output=True, text=True).stdout)]
GLOBAL = {"bpm", "swing", "arpMode", "arpRate", "arpOct", "arpGate", "midiCh", "scale", "root", "sync"}
NP = len(PARAMS)


def f32(x):
    return struct.unpack("f", struct.pack("f", x))[0]


def q_of(i, v):  # pv2_q, in float32 as the C does it
    _, lo, hi, _, _ = PARAMS[i]
    lo, hi, v = f32(lo), f32(hi), f32(v)
    t = f32(f32(v - lo) / f32(hi - lo)) if hi > lo else 0.0
    t = min(max(t, 0.0), 1.0)
    return int(f32(f32(t * 65535.0) + 0.5))


def frame(cmd, payload):
    body = [cmd] + payload
    return [0xF0, 0x7D, 0x53, 0x46, 0x02] + body + [sum(body) & 0x7F, 0xF7]


def hexs(b):
    return " ".join(f"{x:02X}" for x in b)


def b14(v):
    return [v & 0x7F, (v >> 7) & 0x7F]


def name15(s):
    b = [ord(c) for c in s[:15]]
    return b + [0] * (15 - len(b))


def patch(slot, name, qs, blk=None):
    out = b14(slot) + name15(name) + b14(len(qs))
    for q in qs:
        out += [q & 0x7F, (q >> 7) & 0x7F, (q >> 14) & 0x03]
    if blk:  # a pattern block (sqb_t): 0x01, each byte as two 7-bit bytes
        out += [1]
        for b in blk:
            out += [b & 0x7F, (b >> 7) & 1]
    return out


# a sound: every parameter at its default (as the C rounds it), WT POS at q 32768 (0.500 of its range), FM AMT high
base = [q_of(i, p[3]) for i, p in enumerate(PARAMS)]
ids = [p[0] for p in PARAMS]
sound = list(base)
sound[ids.index("wtPos")] = 32768
sound[ids.index("fmAmount")] = 52428
edit = list(sound)
edit[ids.index("wtPos")] = 16384  # 0.250
# the global settings are not a patch's: the sound playing reports them at their defaults
for i, p in enumerate(PARAMS):
    if p[0] in GLOBAL:
        assert sound[i] == base[i]

L = []
w = L.append
w("# SPLFM-MINI1's SysEx (app/sysex.c, docs/SYSEX.md), as the Lab uses it: each request and the answer it gets.")
w("# Written by tests/gen_sysex_test.py from the core's parameter table (run it again when a parameter is added).")
w("# Run by tests/run_tests.sh:  app/build/host/splfm-mini1_host app/tests/sysex.txt app/build/scenarios")
w("wait 4000")
w("sysex_out")
w("# HELLO: protocol 2, the parameter count, 128 slots, the preset in use (0), the version (DEV)")
w("sysex " + hexs(frame(0x01, [])))
w("expect_sysex " + hexs(frame(0x41, [2] + b14(NP) + b14(128) + b14(0) + [ord(c) for c in "DEV"])))
w("# GET NAMES bank 1: 16 empty slots")
w("sysex " + hexs(frame(0x04, [0])))
w("expect_sysex " + hexs(frame(0x44, [0] + [0] * 15 * 16)))
w("# PUT SLOT U1-03 (2): saved")
w("sysex " + hexs(frame(0x11, patch(2, "LAB SOUND", sound))))
w("expect_sysex " + hexs(frame(0x7E, [0x11, 0])))
w("expect user3 1")
w("# its name in the list; the patch back as sent (every value: the same 16 bits)")
w("sysex " + hexs(frame(0x04, [0])))
w("expect_sysex " + hexs(frame(0x44, [0] + [0] * 30 + name15("LAB SOUND") + [0] * 15 * 13)))
w("sysex " + hexs(frame(0x03, b14(2))))
w("expect_sysex " + hexs(frame(0x42, patch(2, "LAB SOUND", sound))))
w("# RENAME it")
w("sysex " + hexs(frame(0x12, b14(2) + name15("Bass 1"))))
w("expect_sysex " + hexs(frame(0x7E, [0x12, 0])))
w("sysex " + hexs(frame(0x03, b14(2))))
w("expect_sysex " + hexs(frame(0x42, patch(2, "Bass 1", sound))))
w("sysex_out")
w("# SELECT it (preset 130): it plays")
w("sysex " + hexs(frame(0x14, b14(130))))
w("expect_sysex " + hexs(frame(0x7E, [0x14, 0])))
w("wait 30")
w("expect preset 130")
w("expect engine0 500")
w("# PUT EDIT: a sound to play now, the preset kept; GET EDIT: it, named")
w("sysex " + hexs(frame(0x10, patch(0x3FFF, "FROM WEB", edit))))
w("expect_sysex " + hexs(frame(0x7E, [0x10, 0])))
w("wait 30")
w("expect engine0 250")
w("expect preset 130")
w("sysex " + hexs(frame(0x02, [])))
w("expect_sysex " + hexs(frame(0x42, patch(0x3FFF, "FROM WEB", edit))))
w("sysex_out")
w("# saved on the FM-1 (SAVE held), it keeps the sound's name: to U1-01")
w("press SAVE")
w("wait 700")
w("release SAVE")
w("wait 30")
w("turn PRESET -2")
w("wait 30")
w("expect save_slot 1")
w("tap SAVE")
w("wait 60")
w("sysex " + hexs(frame(0x03, b14(0))))
w("expect_sysex " + hexs(frame(0x42, patch(0, "FROM WEB", edit))))
w("# CLEAR U1-03 (the slot in use was U1-01 by then): empty")
w("sysex " + hexs(frame(0x13, b14(2))))
w("expect_sysex " + hexs(frame(0x7E, [0x13, 0])))
w("expect user3 0")
w("sysex " + hexs(frame(0x03, b14(2))))
w("expect_sysex " + hexs(frame(0x7E, [0x03, 2])))
w("# CLEAR the slot playing: the first factory preset (B1-01)")
w("sysex " + hexs(frame(0x13, b14(0))))
w("expect_sysex " + hexs(frame(0x7E, [0x13, 0])))
w("wait 30")
w("expect preset 0")
w("sysex_out")
# a SEQ/ARP sound (F3 part 3): its pattern block (the arp on, 140 BPM, 10 % swing, UP-DN 1/16 x2 at 60 %, minor, A)
notes = [57, -1, 60, 57, 64, -1, 60, 62, 57, -1, 65, 64, 69, -1, 64, 60]
acc = 0x1111
blk = [1 | 1 << 1, 16, acc & 0xFF, acc >> 8] + [n & 0xFF for n in notes] + [140, 10, 2 | 3 << 2 | (2 - 1) << 5, 60, 0, 9]
w("# a SEQ/ARP sound: PUT SLOT U1-05 with its pattern block, back as sent")
w("sysex " + hexs(frame(0x11, patch(4, "SEQ SOUND", sound, blk))))
w("expect_sysex " + hexs(frame(0x7E, [0x11, 0])))
w("sysex " + hexs(frame(0x03, b14(4))))
w("expect_sysex " + hexs(frame(0x42, patch(4, "SEQ SOUND", sound, blk))))
w("# SELECT it: its pattern, tempo and arp")
w("sysex " + hexs(frame(0x14, b14(132))))
w("expect_sysex " + hexs(frame(0x7E, [0x14, 0])))
w("wait 30")
w("expect preset 132")
w("expect arp 1")
w("expect bpm10 1400")
w("expect seq_len 16")
w("expect seq_note1 57")
w("expect seq_note2 -1")
w("expect seq_note13 69")
w("expect seq_acc5 1")
w("expect seq_acc6 0")
w("# GET EDIT: the sound playing, with them (the arp is on); the key in it is the FM-1's own (its scale lock kept)")
own = blk[:24] + [5, 0]
w("sysex " + hexs(frame(0x02, [])))
w("expect_sysex " + hexs(frame(0x42, patch(0x3FFF, "SEQ SOUND", sound, own))))
w("# RENAME keeps the block")
w("sysex " + hexs(frame(0x12, b14(4) + name15("Seq 1"))))
w("expect_sysex " + hexs(frame(0x7E, [0x12, 0])))
w("sysex " + hexs(frame(0x03, b14(4))))
w("expect_sysex " + hexs(frame(0x42, patch(4, "Seq 1", sound, blk))))
w("# a sound without one leaves the pattern, tempo and arp as they are")
w("sysex " + hexs(frame(0x10, patch(0x3FFF, "PLAIN", edit))))
w("expect_sysex " + hexs(frame(0x7E, [0x10, 0])))
w("wait 30")
w("expect arp 1")
w("expect bpm10 1400")
w("expect seq_note1 57")
w("# a block that is not one (its marker 2): refused")
badblk = patch(6, "X", sound, blk)
badblk[2 + 15 + 2 + 3 * NP] = 2
w("sysex " + hexs(frame(0x11, badblk)))
w("expect_sysex " + hexs(frame(0x7E, [0x11, 1])))
w("expect user7 0")
w("sysex_out")
w("# errors: a bad checksum (1), a slot past 128 (4), a patch of the wrong length (1)")
bad = frame(0x01, [])
bad[-2] ^= 1
w("sysex " + hexs(bad))
w("expect_sysex " + hexs(frame(0x7E, [0x01, 1])))
w("sysex " + hexs(frame(0x03, b14(200))))
w("expect_sysex " + hexs(frame(0x7E, [0x03, 4])))
w("sysex " + hexs(frame(0x11, patch(5, "X", sound)[:-3])))
w("expect_sysex " + hexs(frame(0x7E, [0x11, 1])))
w("expect user6 0")
w("sysex_out")
w("# CHANGED: the sound changed on the FM-1 (PRESET turned), held still 200 ms: the Lab is told (it follows)")
w("sysex_out")
w("tap GLO")
w("wait 30")
w("tap GLO")
w("wait 30")
w("tap GLO")
w("wait 30")
w("turn PRESET 1")
w("wait 400")
w("expect preset 0")  # (BANKS: from U1, the only user bank with a sound, round to B1: its first, B1-01)
w("expect_sysex " + hexs(frame(0x43, b14(0))))
w("tap HOME")
w("wait 30")
w("# PLAYING and the player's notes (linked): PLAY starts the pattern, each step said (45 on step) and its note sent")
w("# as MIDI (step 1: 57, accented); STOP says so (step 127)")
w("tap ARP")
w("wait 50")
w("tap ARP")
w("wait 50")
w("expect arp 0")
w("sysex_out")
w("out")
w("tap PLAY")
w("wait 400")
w("expect_sysex " + hexs(frame(0x45, [1, 0])))
w("expect_sysex " + hexs(frame(0x45, [1, 1])))
w("expect_out USB 90 39 7F")
w("tap PLAY")
w("wait 100")
w("expect_sysex " + hexs(frame(0x45, [0, 127])))
w("out")
w("# the arp off: a key's own note goes out; on: the arp's notes instead (velocity 100), the key's not")
w("key 7 down 30")
w("wait 100")
w("expect_out USB 90 3C 1E")
w("key 7 up")
w("wait 100")
w("tap ARP")
w("wait 50")
w("expect arp 1")
w("out")
w("key 7 down 30")
w("wait 500")
w("expect_out USB 90 3C 64")
w("expect_out USB 80 3C 00")
w("expect_no_out USB 90 3C 1E")
w("key 7 up")
w("wait 200")
w("tap ARP")
w("wait 50")
w("tap ARP")
w("wait 50")
w("expect arp 0")
w("# OCTAVE: said at a HELLO and as OCT changes (46 o, o = octave + 2); 15 OCTAVE sets it (from the Lab's OCT)")
w("sysex_out")
w("sysex " + hexs(frame(0x01, [])))
w("wait 50")
w("expect_sysex " + hexs(frame(0x46, [2])))
w("tap OCT+")
w("wait 50")
w("expect octave 1")
w("expect_sysex " + hexs(frame(0x46, [3])))
w("sysex " + hexs(frame(0x15, [0])))
w("wait 50")
w("expect_sysex " + hexs(frame(0x7E, [0x15, 0])))
w("expect octave -2")
w("expect_sysex " + hexs(frame(0x46, [0])))
w("sysex " + hexs(frame(0x15, [5])))
w("expect_sysex " + hexs(frame(0x7E, [0x15, 4])))
w("sysex " + hexs(frame(0x15, [2])))
w("wait 50")
w("expect octave 0")
w("# MIDI's notes light their keys (the Lab's while linked): C4 is key 8 at octave 0")
w("midi 90 3C 64")
w("wait 50")
w("expect keys_lit 128")
w("midi 80 3C 00")
w("wait 50")
w("expect keys_lit 0")
(ROOT / "app/tests/sysex.txt").write_text("\n".join(L) + "\n")
print(f"app/tests/sysex.txt: {NP} parameters")
