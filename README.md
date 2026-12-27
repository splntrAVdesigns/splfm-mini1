# SPLFM for the M-VAVE FM-1

**SPLFM** is the wavetable + FM synth from the [SPLNTR Lab](https://www.splntr-microtools.com/lab), built as custom
firmware for the M-VAVE FM-1. One C DSP core powers both the firmware and the browser version on the Lab page.

Status: **pre-alpha (Phase F2a: the engine, ported exactly)**. The keys and MIDI play the SPLFM Mini engine
(`app/core/`, splfm-core: wavetables, 2-operator FM, filter, envelope, LFO, drive and ping-pong delay) with the Lab
page's ten presets, tested sample by sample against the browser's (`tests/core/`). The screen is still the
bring-up view; the device's own controls come in Phase F3. For testers only.

- **Build / install:** [BUILDING.md](BUILDING.md). Every push builds `splfm.fwsc` in CI (Actions › ci › artifacts).
- **Credits and licences:** [CREDITS.md](CREDITS.md), `LICENSES/`.
- **Plan:** phases F0 to F7 in the SPLNTR project's *SPLFM-FM1-FIRMWARE-PLAN*.

Built on [fm1-base](https://github.com/charlesvestal/fm1-base) (Charles Vestal) and
[felucca-bsp](https://github.com/hugelton/felucca-bsp) (Leo Kuroshita). Licence: MPL-2.0.

Not affiliated with or endorsed by M-VAVE. Installing custom firmware is at your own risk.
