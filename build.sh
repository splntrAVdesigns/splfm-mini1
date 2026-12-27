#!/bin/sh
# SPDX-License-Identifier: MPL-2.0
# Copyright (C) 2026 Charles Vestal (fm1-ctl's build.sh, the layout fm1-base's template expects)
# Copyright (C) 2026 SPLNTR (splntrAVdesigns)
# Build SPLFM with fm1-base (base/, a git submodule; see BUILDING.md).
#   ./build.sh                    app/build/splfm-mini1.fwsc   (JieLi toolchain + AC79 SDK files)
#   ./build.sh --release X.Y      app/build/splfm-mini1-X.Y.fwsc, identity FM-1_2577XXYYZZ
#   ./build.sh --host             the host simulator: app/build/host/splfm-mini1_host
#   ./build.sh --web              the browser emulator: app/build/emu/
#   ./build.sh --no-ble ...       without Bluetooth
#   JIELI_TOOLCHAIN  JieLi Linux toolchain (unset: the pinned one base/tools/setup_toolchain.sh puts in base/.toolchain/)
#   AC79_SDK         JieLi AC79 SDK files (unset: base/.toolchain/ac79-sdk, from the same script)
#   PYTHON           a Python with Pillow (and libraqm, for the fonts)
set -e
cd "$(dirname "$0")"
[ -f base/tools/build.py ] || { echo "build.sh: no fm1-base in base/ (git submodule update --init --recursive)"; exit 1; }
PY="${PYTHON:-python3}"
"$PY" -c 'import PIL' 2>/dev/null || { echo "build.sh: $PY has no Pillow (pip3 install Pillow)"; exit 1; }
exec "$PY" base/tools/build.py app "$@"
