# splfm-core's tests

`tests/run_tests.sh` runs these with the rest. To run only these:

```sh
sh tests/run_tests.sh              # everything, these included
node tests/core/gen_presets.mjs    # after changing ref/presets.ts: regenerate app/core/splfm_presets.c
```

| Test | What it checks |
| --- | --- |
| `core_test.c` | The device build's unit tests. The wavetables are peak-normalised and have their guard samples. Parameters clamp to their ranges, and NaN or infinity never gets in. The ping-pong delay's echoes land at the right sample (L at T, R at 2T, L at 3T) and at the right weights (wet/dry, 20 % feedback each way). The drive stays under its make-up gain at any input. The limiter holds its ceiling and lets go in 120 ms. A 20,000-step fuzz (presets, out-of-range and non-finite values, notes, bends) puts out nothing non-finite. Renders are deterministic (the S&H LFO included). |
| `golden.mjs` | The voice against the browser's. Every factory preset, plus timed (sample-accurate) notes, legato with retrig off, every LFO shape and destination, and parameter sweeps while playing. Each is played to `ref/splfm-processor.js` in Node and to two builds of the core. The results are below. |
| `golden.mjs` + `splfm-core.wasm` | The WebAssembly build (`tools/build_wasm.sh`, what the Lab page runs) renders every scenario **bit for bit** what the device build does. |
| `gen_presets.mjs --check` | `app/core/splfm_presets.c` is what `ref/presets.ts` says. |

The golden test's two builds:

- **ref** (`-DSPLFM_REF`) has the browser's 1024-sample float tables, double state and libm. It must match the JS
  voice to 100 dB or better, and does at 101 to 138 dB: what is left is float rounding. The port is exact.
- **device** is what the FM-1 and the emulator run: 512-sample int16 tables (98 KB, in the pool), single-precision
  float and fm1-base's fastmath. It must stay at 50 dB or better, and runs at 57 to 88 dB. The difference is the
  oscillators' pitch, last digits of float, which shows as a slow phase drift over seconds of a held note. It is far
  under what you can hear. The lowest is Reese Growl, whose FM feedback (0.72) magnifies any difference.
  The phases are 32-bit fractions on the device (an accumulating float phase drifted 25 dB more).

The device's core units are compiled with `-Wdouble-promotion -Werror`: on the FM-1's float-only FPU, one bare
`0.5` in the sample loop would be software double maths. Write constants as `K(0.5)` in `splfm_core.c`.

`ref/` holds copies of the website's files at splntr-web commit `17e93f7` (`public/lab/splfm-processor.js`,
`src/lib/lab/splfm/presets.ts`). When the website's voice changes, copy them again, regenerate the presets and
port the change.

The fx (drive, delay) are not compared with the browser's. Those are Web Audio's native nodes, which don't run in
Node, so `core_test.c` checks them by their specifications in `engine.ts` instead.
