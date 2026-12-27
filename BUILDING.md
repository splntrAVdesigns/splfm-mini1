# Building SPLFM

## Layout

| Path | What |
| --- | --- |
| `app/` | SPLFM itself: `app.c` / `app.h` (the app's side of fm1-base's contract), `fm1.toml` (build, identity, hub metadata), tests, manual, site page |
| `app/core/` | splfm-core, the SPLFM engine in portable C99 (no platform headers): the voice, the fx, the parameters and the presets. The FM-1, the emulator and (next) the Lab page run it |
| `base/` | [fm1-base](https://github.com/charlesvestal/fm1-base), a git submodule **pinned** to a reviewed commit (with felucca-bsp in `base/bsp/`) |
| `build.sh` | Builds the app with `base/tools/build.py` |
| `web/`, `tools/build_wasm.sh` | splfm-core as WebAssembly for the SPLNTR Lab's `/lab` (clang `--target=wasm32`, no Emscripten): `tools/build_wasm.sh` writes `app/build/wasm/splfm-core.wasm` and its provenance `.json`, which go to splntr-web's `public/lab/` |
| `tests/run_tests.sh` | Host-simulator tests, splfm-core's tests (`tests/core/`: unit tests, golden renders against the website's JS voice; needs Node), and the update path when a package is built |
| `.github/workflows/ci.yml` | Every push / PR: builds `splfm-mini1.fwsc`, runs the tests, builds the browser emulator, uploads both as artifacts |
| `.github/workflows/release.yml` | A `vX.Y` tag: signed, attested release through the shared FM-1 builder (`zvenson/fm1-build@v1`) |

Coming in Phase F2: `core/`, **splfm-core**, the C99 DSP engine shared by this firmware and the SPLNTR Lab website (WASM).

## Get the code

    git clone --recursive https://github.com/splntrAVdesigns/splfm-mini1
    cd splfm-mini1

## The quickest way: CI

Every push builds the FM-1 package on GitHub. Open the run under **Actions › ci** and download:

- `splfm-mini1-fwsc-<commit>`: `splfm-mini1.fwsc` (install it), its SHA-256, the app image and `firmware.json`;
- `splfm-emulator-<commit>`: the browser emulator (open `index.html` from a local web server).

## Build locally

Linux x86-64 runs JieLi's toolchain natively; macOS runs it in a container (Docker or podman, see fm1-base's README).

    base/tools/setup_toolchain.sh --only jieli,ac79-sdk,python   # pinned, SHA-256 checked, into base/.toolchain
    PYTHON=base/.venv/bin/python ./build.sh                      # app/build/splfm-mini1.fwsc
    PYTHON=base/.venv/bin/python sh tests/run_tests.sh           # core + simulator tests + update path

Without the JieLi toolchain you can still run the simulator and the emulator:

    ./build.sh --host            # app/build/host/splfm-mini1_host
    app/build/host/splfm-mini1_host app/tests/basic.txt app/build/host
    ./build.sh --web             # app/build/emu/ (needs Emscripten 6.0.10)

## Install on an FM-1

Before the first install: back up your FM-1 (M-Flasher's backup) and keep M-VAVE's stock V15/V16 package. Use a
USB **data** cable.

    python3 base/tools/fm1_install.py app/build/splfm-mini1.fwsc     # finds the FM-1 over USB-MIDI

Or use fm1-base's installer page in Chrome or Edge (Web MIDI). SPLFM's own installer page arrives on
splntr-microtools.com/lab/fm1 in Phase F5. To go back to stock, install M-VAVE's package the same way (or M-VAVE's
FM1 Workbench).

## Identity

SPLFM's package identity is `FM-1_2577`: dev builds are `FM-1_257700`, and release X.Y.Z is `FM-1_2577XXYYZZ`. It is
SPLFM's own, so other firmwares and the hubs can tell it apart; never reuse another firmware's.

## Updating fm1-base

`base/` stays pinned. To move it: `git -C base fetch origin && git -C base checkout <commit>`, then
`git -C base submodule update --init --recursive`, run the tests, and commit the new pin in its own PR (fm1-base's
`plat.h` and `fm1.toml` settings can still change before its 1.0).
