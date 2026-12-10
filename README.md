# SPLFM for the M-VAVE FM-1

**SPLFM** is the wavetable + FM synth from the [SPLNTR Lab](https://www.splntr-microtools.com/lab), built as custom
firmware for the M-VAVE FM-1. One C DSP core powers both the firmware and the browser version on the Lab page.

Status: **pre-alpha (Phase F1: toolchain + "SPLFM hello")**. This build is the platform bring-up, fm1-base's
template renamed: the keys play a simple voice, every control shows on the screen, settings save, and MIDI works over
USB, Bluetooth and TRS. The SPLFM engine arrives in Phase F2. For testers only.

- **Build / install:** [BUILDING.md](BUILDING.md). Every push builds `splfm.fwsc` in CI (Actions › ci › artifacts).
- **Credits and licences:** [CREDITS.md](CREDITS.md), `LICENSES/`.
- **Plan:** phases F0 to F7 in the SPLNTR project's *SPLFM-FM1-FIRMWARE-PLAN*.

Built on [fm1-base](https://github.com/charlesvestal/fm1-base) (Charles Vestal) and
[felucca-bsp](https://github.com/hugelton/felucca-bsp) (Leo Kuroshita). Licence: MPL-2.0.

Not affiliated with or endorsed by M-VAVE. Installing custom firmware is at your own risk.
