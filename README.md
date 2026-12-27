# SPLFM-MINI1 for the M-VAVE FM-1

**SPLFM-MINI1** is the FM wavetable synth from the [SPLNTR Lab](https://www.splntr-microtools.com/lab), built as custom
firmware for the M-VAVE FM-1. One C DSP core powers both the firmware and the browser version on the Lab page.

Status: **pre-alpha (Phase F2b: POLY 4, ECO 8, unison, sub and noise, 16 wavetables and warp, multimode filter, MOD ENV, an 8-slot mod matrix, LFO 2, tempo sync, glide, chorus, reverb, OTT and a synced delay)** · **F3: 128 user slots (hold SAVE) · F4: GLOBAL settings, the clock and swing, ARP with latch, the 16-step sequencer with step entry, scale lock, MIDI clock in and out, the keys lit by the arp and the sequencer**. The keys and MIDI play the SPLFM-MINI1
engine (`app/core/`, splfm-core, tested sample by sample against the browser's in `tests/core/`) with the Lab page's
ten presets and three templates, and the FM-1's screen has the Lab's five pages (OSC, FM, ENV, LFO, FX), VOICE and SUB on
K1-K4, SELECT and ALGO, plus a Play view with a live oscilloscope and spectrum in five color palettes (`app/ui.c`).
For testers only.

- **Build / install:** [BUILDING.md](BUILDING.md). Every push builds `splfm-mini1.fwsc` in CI (Actions › ci › artifacts).
- **Credits and licences:** [CREDITS.md](CREDITS.md), `LICENSES/`.
- **Plan:** phases F0 to F7 in the SPLNTR project's *SPLFM-FM1-FIRMWARE-PLAN*.

Built on [fm1-base](https://github.com/charlesvestal/fm1-base) (Charles Vestal) and
[felucca-bsp](https://github.com/hugelton/felucca-bsp) (Leo Kuroshita). Licence: MPL-2.0.

Not affiliated with or endorsed by M-VAVE. Installing custom firmware is at your own risk.
