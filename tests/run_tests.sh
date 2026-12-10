#!/bin/sh
# SPDX-License-Identifier: MPL-2.0
# Copyright (C) 2026 Charles Vestal (fm1-ctl's tests/run_tests.sh)
# Copyright (C) 2026 SPLNTR (splntrAVdesigns)
# SPLFM's tests: the whole app in fm1-base's host simulator (app/tests/*.txt: keys, MIDI, settings across a reboot,
# the sound, the screen reader, the companion files), with and without Bluetooth, and, when the package has been
# built (./build.sh), the update path: an older install updating to this one. splfm-core's own DSP tests join in F2.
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
if [ -f $B/splfm.fwsc ]; then
    run ota-entry sh -c "$CC -w -o $OUT/ota_test base/tests/ota_test.c && $OUT/ota_test $B/splfm.fwsc"
    run update-loader sh -c "head -c 100000 $B/splfm.bin > $OUT/old_app.bin && \
        $PY base/tools/fm1pkg_make.py $OUT/old_app.bin $B/loader/ota.bin $OUT/old.fwsc >/dev/null && \
        $CC -w -o $OUT/ldr_test base/tests/ldr_test.c && $OUT/ldr_test $OUT/old.fwsc $B/splfm.fwsc"
else
    echo "  skip update path (no $B/splfm.fwsc: ./build.sh)"
fi
run host-build sh build.sh --host
mkdir -p $B/scenarios
for t in basic companion; do
    run "scenario-$t" scenario $B/host/splfm_host app/tests/$t.txt $B/scenarios
done
run host-build-usb sh build.sh --host --no-ble
[ $FAIL -eq 0 ] && echo "all tests passed" || echo "TESTS FAILED"
exit $FAIL
