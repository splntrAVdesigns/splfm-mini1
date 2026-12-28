#!/bin/sh
# SPDX-License-Identifier: MPL-2.0
# Builds splfm-core as WebAssembly for the SPLNTR Lab (web/splfm_wasm.c): clang's wasm32 target and wasm-ld, no
# Emscripten, no libc, no imports. Writes the module and its provenance (this repo's commit, the compiler, SHA-256).
#   tools/build_wasm.sh [OUT_DIR]        (default app/build/wasm)
#   then copy OUT_DIR/splfm-core.wasm and splfm-core.json to splntr-web's public/lab/, and OUT_DIR/core-params.json
#   (the parameter table: splfm patch v2's order and ranges, tools/params_json.c) to its src/lib/lab/splfm/
set -eu
cd "$(dirname "$0")/.."
OUT="${1:-app/build/wasm}"
CLANG="${CLANG:-clang}"
mkdir -p "$OUT"
"$CLANG" --target=wasm32 -O2 -ffp-contract=off -std=c99 -Wall -Wextra -Werror -Wdouble-promotion \
    -nostdlib -fno-builtin -Iapp/core -Ibase/include \
    -Wl,--no-entry -Wl,--export-memory -Wl,--strip-all \
    -o "$OUT/splfm-core.wasm" web/splfm_wasm.c app/core/splfm_core.c app/core/splfm_presets.c
SHA=$(sha256sum "$OUT/splfm-core.wasm" | cut -d' ' -f1)
COMMIT=$(git rev-parse --short=12 HEAD)
DIRTY=$(git status --porcelain -- app/core web tools/build_wasm.sh | grep -q . && echo true || echo false)
CC_VER=$("$CLANG" --version | head -1)
cat > "$OUT/splfm-core.json" <<EOF
{
  "name": "splfm-core",
  "source": "https://github.com/splntrAVdesigns/splfm-mini1",
  "commit": "$COMMIT",
  "dirty": $DIRTY,
  "compiler": "$CC_VER",
  "build": "tools/build_wasm.sh",
  "sha256": "$SHA",
  "bytes": $(wc -c < "$OUT/splfm-core.wasm")
}
EOF
"${CC:-cc}" -std=c99 -Iapp/core -Ibase/include tools/params_json.c app/core/splfm_core.c app/core/splfm_presets.c -lm \
    -o "$OUT/params_json"
"$OUT/params_json" > "$OUT/core-params.json"
rm -f "$OUT/params_json"
echo "wrote $OUT/splfm-core.wasm ($(wc -c < "$OUT/splfm-core.wasm") B, sha256 $SHA)"
