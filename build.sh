#!/bin/sh
# SPDX-License-Identifier: MPL-2.0
# Copyright (C) 2026 Charles Vestal (fm1-ctl's build.sh, the layout fm1-base's template expects)
# Copyright (C) 2026 SPLNTR (splntrAVdesigns)
# Build SPLFM with fm1-base (base/, a git submodule; see BUILDING.md).
#   ./build.sh                    app/build/splfm.fwsc   (JieLi toolchain + AC79 SDK files)
#   ./build.sh --release X.Y      app/build/splfm-X.Y.fwsc, identity FM-1_2577XXYYZZ
#   ./build.sh --host             the host simulator: app/build/host/splfm_host
#   ./build.sh --web              the browser emulator: app/build/emu/
#   ./build.sh --no-ble ...       without Bluetooth
#   JIELI_TOOLCHAIN  JieLi Linux toolchain (default: base/.toolchain/jieli via base/tools/setup_toolchain.sh)
#   AC79_SDK         JieLi AC79 SDK checkout (default: base/.toolchain/ac79-sdk)
#   PYTHON           a Python with Pillow (and libraqm, for the fonts)
set -e
cd "$(dirname "$0")"
[ -f base/tools/build.py ] || { echo "build.sh: no fm1-base in base/ (git submodule update --init --recursive)"; exit 1; }
[ -n "${JIELI_TOOLCHAIN:-}" ] || [ ! -d base/.toolchain/jieli ] || export JIELI_TOOLCHAIN="$PWD/base/.toolchain/jieli"
[ -n "${AC79_SDK:-}" ] || [ ! -d base/.toolchain/ac79-sdk ] || export AC79_SDK="$PWD/base/.toolchain/ac79-sdk"
PY="${PYTHON:-python3}"
"$PY" -c 'import PIL' 2>/dev/null || { echo "build.sh: $PY has no Pillow (pip3 install Pillow)"; exit 1; }
exec "$PY" base/tools/build.py app "$@"
