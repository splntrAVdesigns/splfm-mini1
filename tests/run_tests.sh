#!/bin/sh
# SPDX-License-Identifier: MPL-2.0
# Copyright (C) 2026 Charles Vestal (fm1-ctl's tests/run_tests.sh)
# Copyright (C) 2026 SPLNTR (splntrAVdesigns)
# SPLFM's tests: the whole app in fm1-base's host simulator (app/tests/*.txt: keys, MIDI, settings across a reboot,
# the sound, the screen reader, the companion files, the engine's presets), with and without Bluetooth; splfm-core's
# own (tests/core: its unit tests and its golden renders against the website's JS voice); and, when the package has
# been built (./build.sh), the update path: an older install updating to this one.
#   tests/run_tests.sh
set -u
cd "$(dirname "$0")/.."
CC="${CC:-cc}"
PY="${PYTHON:-python3}"
B=app/build
OUT=$B/tests
FAIL=0
mkdir -p "$OUT"
run() {
    name="$1"; shift
    if "$@" > "$OUT/$name.log" 2>&1; then
        echo "  ok   $name"
    else
        echo "  FAIL $name (see $OUT/$name.log)"
        tail -15 "$OUT/$name.log" | sed 's/^/       /'
        FAIL=1
    fi
}
# a scenario passes when the simulator exits 0 and prints no "EXPECTATIONS FAILED"
scenario() {
    bin="$1" file="$2" out="$3"
    log=$("$bin" "$file" "$out" 2>&1); rc=$?
    printf '%s\n' "$log"
    [ $rc -eq 0 ] && ! printf '%s' "$log" | grep -q "EXPECTATIONS FAILED"
}
if [ -f $B/splfm-mini1.fwsc ]; then
    run ota-entry sh -c "$CC -w -o $OUT/ota_test base/tests/ota_test.c && $OUT/ota_test $B/splfm-mini1.fwsc"
    run update-loader sh -c "head -c 100000 $B/splfm-mini1.bin > $OUT/old_app.bin && \
        $PY base/tools/fm1pkg_make.py $OUT/old_app.bin $B/loader/ota.bin $OUT/old.fwsc >/dev/null && \
        $CC -w -o $OUT/ldr_test base/tests/ldr_test.c && $OUT/ldr_test $OUT/old.fwsc $B/splfm-mini1.fwsc"
else
    echo "  skip update path (no $B/splfm-mini1.fwsc: ./build.sh)"
fi
# splfm-core: the device build (float only: a double would be software maths on the FM-1) and the reference build
C=$OUT/core
mkdir -p $C
CW="-std=c99 -O2 -ffp-contract=off -Wall -Wextra -Werror -Wno-unused-parameter"
# (the core's own units checked for doubles; the tests print with printf, which takes doubles)
run core-build sh -c "$CC $CW -Wdouble-promotion -Iapp/core -Ibase/include -c app/core/splfm_core.c -o $C/core.o && \
    $CC $CW -Wdouble-promotion -Iapp/core -c app/core/splfm_presets.c -o $C/presets.o && \
    $CC $CW -Iapp/core -Ibase/include tests/core/core_test.c tests/core/fx_exact.c $C/core.o $C/presets.o -lm \
        -o $C/core_test && \
    $CC $CW -Iapp/core tests/core/splfm_render.c $C/core.o $C/presets.o -o $C/splfm_render_dev && \
    $CC $CW -DSPLFM_REF -Iapp/core tests/core/splfm_render.c app/core/splfm_core.c app/core/splfm_presets.c -lm \
        -o $C/splfm_render_ref && \
    $CC $CW -Iapp/core tests/core/player_render.c $C/core.o $C/presets.o -o $C/player_render"
run core-unit $C/core_test
if command -v node >/dev/null 2>&1; then
    run core-presets node tests/core/gen_presets.mjs --check
    WASM=""                                  # the Lab page's WebAssembly build, when clang can make it
    if run core-wasm sh tools/build_wasm.sh $C/wasm; then WASM=$C/wasm/splfm-core.wasm; fi
    run core-golden node tests/core/golden.mjs $C $WASM
    if [ -n "$WASM" ]; then run core-wasm-player node tests/core/wasm_player.mjs $WASM $C/player_render; fi
    if [ -n "$WASM" ]; then run library node tests/library/check.mjs $WASM $C/wasm/core-params.json; fi
    if [ -n "$WASM" ]; then run library-data python3 tools/gen_library.py $C/wasm/core-params.json --check; fi
    tail -16 $OUT/core-golden.log | sed 's/^/       /'
elif [ -n "${CI:-}" ]; then
    echo "  FAIL core-golden (no node: the golden renders need it)"; FAIL=1
else
    echo "  skip core-golden (no node)"
fi
run host-build sh build.sh --host
mkdir -p $B/scenarios
for t in basic companion engine ui intro banks sysex library viz lights; do
    run "scenario-$t" scenario $B/host/splfm-mini1_host app/tests/$t.txt $B/scenarios
done
run host-build-usb sh build.sh --host --no-ble
[ $FAIL -eq 0 ] && echo "all tests passed" || echo "TESTS FAILED"
exit $FAIL
