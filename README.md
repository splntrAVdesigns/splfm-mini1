# SPLFM-MINI1 for the M-VAVE FM-1

**SPLFM-MINI1** is the FM wavetable synth from the [SPLNTR Lab](https://www.splntr-microtools.com/lab), built as custom
firmware for the M-VAVE FM-1. One C DSP core (`app/core/`, splfm-core) powers both the firmware and the browser
version on the Lab page, so a sound plays the same on both.

![The Play view](app/docs/img/screen-play.png "The Play view")

**Status: 1.0.0-beta2, for testers.** The engine, the screen, the 128-sound library, user slots, the sequencer
and arp, and the Lab link are done and tested on hardware. What changed: [CHANGELOG.md](CHANGELOG.md). Coming next:
an install page on splntr-microtools.com, a quickstart and a recovery guide.

## What it does

- **Sound:** two-operator FM and 16 wavetables with warp; sub oscillator and noise; a per-voice multimode filter
  (LP 12, LP 24, BP, HP, NOTCH) with drive and key tracking; MONO, POLY 4 or ECO 8 with up to 7 unison copies; glide.
- **Movement:** amp envelope and MOD ENV, two LFOs with tempo sync, and an 8-slot mod matrix.
- **Effects:** drive, chorus, a BPM-synced ping-pong delay, a plate reverb, OTT and a limiter.
- **128 factory sounds** in 8 banks: BASS, LEAD, PAD, KEYS/PLUCK, SEQ/ARP (each with its own pattern), FX/ATMOS,
  EXPERIMENTAL, and CLASSICS + INIT templates. Shown as `B1-03 ACID LINE`.
- **128 user slots** (U1 to U8): hold SAVE to save a sound, with its pattern when it has one.
- **Performance:** an arp (with latch) and a 16-step sequencer with step entry, scale lock, swing, and MIDI clock in
  over USB, Bluetooth and TRS, and out over USB and Bluetooth. The keys light with the notes the arp and sequencer play.
- **The Lab link:** over USB (Chrome, Edge, Opera) the Lab page and the FM-1 follow each other: sounds, knobs,
  patterns, the octave and notes, both ways. The Lab's share links and `.syx` bank files carry the whole sound.

## Getting around on the FM-1

| Button | What it does |
| --- | --- |
| HOME | The Play view (scope and spectrum), and back to the last page |
| SEL | The next module: OSC → FM → ENV → LFO → FX → OSC |
| EDIT | The open module's extra pages: OSC → VOICE → SUB, ENV → MOD ENV, LFO → LFO 2 → MATRIX, FX → FILTER → SPACE |
| ENV · LFO · FX | Open those modules directly |
| GLO | GLOBAL (tempo, swing, clock, scale), then ARP, then BANKS |
| PRESET | The next sound in the bank (pick the bank on the BANKS page) |
| SAVE | Press: save the settings. Hold: save the sound to a user slot |
| ARP · SEQ · PLAY · REC | The arp, the sequencer page, start/stop, step entry |

The full guide is the [manual](app/docs/MANUAL.md). The Lab link's protocol is in [SYSEX.md](app/docs/SYSEX.md).

## Build, test and install

- **Build and install:** [BUILDING.md](BUILDING.md). A release package (`tools/make_release.sh`) holds the `.fwsc`,
  `SHA256SUMS`, the manual, the changelog and the licences. `./build.sh` makes `app/build/splfm-mini1.fwsc`;
  `./build.sh --web` makes the browser emulator, which the site serves at `/lab/splfm-mini1`.
- **Tests:** `tests/run_tests.sh` (the core against the browser's sample by sample, the screen and button scenarios,
  SysEx and the library). GitHub Actions is paused for now, so the tests run locally before each pull request.
- **Install on a Mac without the M-Flasher window:**
  `sudo /Applications/M-Flasher.app/Contents/MacOS/M-Flasher firmware --restart splfm-mini1-<commit>.fwsc`
  (download mode: hold REC while switching on). Take a full backup with M-Flasher first.

## Credits and licence

Built on [fm1-base](https://github.com/charlesvestal/fm1-base) (Charles Vestal) and
[felucca-bsp](https://github.com/hugelton/felucca-bsp) (Leo Kuroshita). Licence: MPL-2.0. See
[CREDITS.md](CREDITS.md) and `LICENSES/`.

Not affiliated with or endorsed by M-VAVE. Installing custom firmware is at your own risk.
