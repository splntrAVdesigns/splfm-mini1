# Credits

SPLFM-MINI1 is made by **SPLNTR** (splntrAVdesigns), MPL-2.0. Its sound engine comes from SPLFM Mini in the
[SPLNTR Lab](https://www.splntr-microtools.com/lab).

It is built on:

- **[fm1-base](https://github.com/charlesvestal/fm1-base)** by Charles Vestal and contributors (MPL-2.0): the platform
  layer (screen, panel, audio, MIDI, storage, the screen reader), the host simulator, the browser emulator, the
  build and the installer. SPLFM-MINI1's `app/` started as fm1-base's `template/`. See `base/CREDITS.md` for everyone in it.
- **[felucca-bsp](https://github.com/hugelton/felucca-bsp)** by Leo Kuroshita and contributors (MPL-2.0): the chip,
  the board, the update loader and the packaging, from his firmware [Felucca](https://github.com/hugelton/Felucca).
- **fm1-base's own Bluetooth stack** (`ble_stack = "own"`) by Henri David, from
  [Optimist](https://github.com/w0ts/optimist), taken under MPL-2.0; with micro-ecc by Kenneth MacKay (BSD-2-Clause)
  and AOSP's SBC encoder (Apache-2.0). No JieLi binary libraries are linked.
- **JieLi's AC79 SDK**: three build files (`uboot.boot`, `cfg_tool.bin`, `eq_cfg_hw.bin`), Apache-2.0, fetched at
  build time and never committed. The JieLi Linux toolchain compiles it.

Thanks to the FM-1 community (r/MVaveFM1, The Firmware Hub, the Elektronauts FM-1 thread) for the reverse
engineering and tools this rests on.

M-VAVE and FM-1 are trademarks of their owners. SPLFM-MINI1 is not affiliated with or endorsed by M-VAVE.
