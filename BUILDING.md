# Building SPLFM-MINI1

## Layout

| Path | What |
| --- | --- |
| `app/` | SPLFM-MINI1 itself: `app.c` / `app.h` (the app's side of fm1-base's contract), `fm1.toml` (build, identity, hub metadata), tests, manual, site page |
| `app/core/` | splfm-core, the SPLFM engine in portable C99 (no platform headers): the voice, the fx, the parameters, the player (arp and sequencer). The FM-1, the emulator and the Lab page run it |
| `base/` | [fm1-base](https://github.com/charlesvestal/fm1-base), a git submodule **pinned** to a reviewed commit (with felucca-bsp in `base/bsp/`) |
| `build.sh` | Builds the app with `base/tools/build.py` |
| `web/`, `tools/build_wasm.sh` | splfm-core as WebAssembly for the SPLNTR Lab's `/lab` (clang `--target=wasm32`, no Emscripten): `tools/build_wasm.sh` writes `app/build/wasm/splfm-core.wasm` and its provenance `.json`, which go to splntr-web's `public/lab/` |
| `tests/run_tests.sh` | Host-simulator tests, splfm-core's tests (`tests/core/`: unit tests, golden renders against the website's JS voice; needs Node), the library and SysEx checks, and the update path when a package is built |
| `tools/make_release.sh` | The release package: tests, `--release` build, checksums, licences and docs in `dist/` |
| `.github/workflows/ci.yml` | Builds and tests on every push / PR, **when GitHub Actions is on** (paused since Dec 2026: run the tests locally) |
| `.github/workflows/release.yml` | A `vX.Y.Z` tag: signed, attested release through the shared FM-1 builder (`zvenson/fm1-build@v1`), when Actions is on |

## Get the code

    git clone --recursive https://github.com/splntrAVdesigns/splfm-mini1
    cd splfm-mini1

## The quickest way: a release

Download the latest release package (`splfm-mini1-X.Y.Z.zip`): the `.fwsc` to install, `SHA256SUMS`, the manual,
the changelog and the licences. Check the package before installing:

    shasum -a 256 -c SHA256SUMS        # macOS (sha256sum -c on Linux)

GitHub Actions, which used to build every push, is paused for now; build locally as below.

## Build locally

Linux x86-64 runs JieLi's toolchain natively; macOS runs it in a container (Docker or podman, see fm1-base's README).

    base/tools/setup_toolchain.sh --only jieli,ac79-sdk,python   # pinned, SHA-256 checked, into base/.toolchain
    PYTHON=base/.venv/bin/python ./build.sh                      # app/build/splfm-mini1.fwsc
    PYTHON=base/.venv/bin/python sh tests/run_tests.sh           # core + simulator tests + update path

A release package (tests, the `--release` build, checksums and docs in `dist/`):

    PYTHON=base/.venv/bin/python tools/make_release.sh 1.0.0-beta1   # dist/splfm-mini1-1.0.0-beta1/ and .zip

Without the JieLi toolchain you can still run the simulator and the emulator:

    ./build.sh --host            # app/build/host/splfm-mini1_host
    app/build/host/splfm-mini1_host app/tests/basic.txt app/build/host
    ./build.sh --web             # app/build/emu/ (needs Emscripten 6.0.10)

## Install on an FM-1

Before the first install: back up your FM-1 (M-Flasher's backup) and keep M-VAVE's stock V15/V16 package. Use a
USB **data** cable.

    python3 base/tools/fm1_install.py app/build/splfm-mini1.fwsc     # finds the FM-1 over USB-MIDI

Or with M-Flasher (download mode: hold REC while switching the FM-1 on). On older macOS, where M-Flasher's file
dialog doesn't return the file, use its command line:

    sudo /Applications/M-Flasher.app/Contents/MacOS/M-Flasher firmware --restart splfm-mini1-X.Y.Z.fwsc

SPLFM-MINI1's own install page is splntr-microtools.com/lab/splfm-mini1/install. To go back to stock, restore your
M-Flasher backup, or install M-VAVE's package the same way (or M-VAVE's FM1 Workbench).

## Identity

SPLFM-MINI1's package identity is `FM-1_2577`: dev builds are `FM-1_257700`, and release X.Y.Z is
`FM-1_2577XXYYZZ` (1.0.0 is `FM-1_2577010000`). A suffix (`-beta1`) isn't part of the identity, so a beta and its
release share one; the version string tells them apart. It is SPLFM-MINI1's own, so other firmwares and the hubs can tell it apart; never reuse another firmware's.

## Updating fm1-base

`base/` stays pinned. To move it: `git -C base fetch origin && git -C base checkout <commit>`, then
`git -C base submodule update --init --recursive`, run the tests, and commit the new pin in its own PR (fm1-base's
`plat.h` and `fm1.toml` settings can still change before its 1.0).
