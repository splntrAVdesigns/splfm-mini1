#!/bin/sh
# SPDX-License-Identifier: MPL-2.0
# Copyright (C) 2026 SPLNTR (splntrAVdesigns)
# Builds SPLFM-MINI1's release package from a clean tree:
#   tools/make_release.sh 1.0.0-beta1
# runs the tests, builds the release package (./build.sh --release VERSION) and gathers it with its checksums,
# firmware.json, the licences, credits, changelog, README and manual into dist/splfm-mini1-VERSION/ and a .zip beside it,
# and the install page's files (make_site.py) into dist/splfm-mini1-VERSION-site/.
# (Until GitHub Actions is back, this is the release; the signed, attested one comes from .github/workflows/release.yml.)
set -eu
cd "$(dirname "$0")/.."
VERSION="${1:?usage: tools/make_release.sh X.Y.Z[-suffix]}"
case "$VERSION" in *.*-*.*) echo "make_release: no dot after the suffix's dash (fm1-base: X.Y[.Z][-suffix])"; exit 1;; esac
[ -z "$(git status --porcelain --untracked-files=no)" ] || { echo "make_release: commit your changes first"; exit 1; }
grep -q "^## $VERSION " CHANGELOG.md || { echo "make_release: CHANGELOG.md has no '## $VERSION' section"; exit 1; }

PY="${PYTHON:-python3}"
COMMIT=$(git rev-parse --short HEAD)
OUT="dist/splfm-mini1-$VERSION"

sh tests/run_tests.sh
"$PY" base/tools/build.py app --release "$VERSION"
PKG="app/build/splfm-mini1-$VERSION.fwsc"
[ -f "$PKG" ] || { echo "make_release: no $PKG"; exit 1; }

rm -rf "$OUT" "$OUT.zip"
mkdir -p "$OUT/LICENSES" "$OUT/docs/img"
cp "$PKG" "$OUT/"
cp app/build/firmware.json "$OUT/firmware.json"
cp LICENSE CREDITS.md CHANGELOG.md BUILDING.md "$OUT/"
sed 's|app/docs/|docs/|g' README.md > "$OUT/README.md"      # (the docs sit in docs/ in the package)
cp LICENSES/* "$OUT/LICENSES/"
cp app/docs/MANUAL.md app/docs/SYSEX.md "$OUT/docs/"
cp app/docs/img/* "$OUT/docs/img/"
printf '%s\n' "SPLFM-MINI1 $VERSION" "commit $COMMIT" "built $(date -u +%Y-%m-%dT%H:%M:%SZ)" > "$OUT/BUILD.txt"
(cd "$OUT" && find . -type f ! -name SHA256SUMS | sed 's|^\./||' | LC_ALL=C sort | xargs sha256sum > SHA256SUMS)
# the install page's files (fm1-base's installer, the package, m-bootloader) for splntr-web's
# npm run sync:splfm-install: dist/splfm-mini1-VERSION-site/
rm -rf "$OUT-site"
"$PY" base/tools/make_site.py app "$PKG" "$VERSION" "$OUT-site" >/dev/null
(cd dist && zip -qr "splfm-mini1-$VERSION.zip" "splfm-mini1-$VERSION")
(cd dist && sha256sum "splfm-mini1-$VERSION.zip" > "splfm-mini1-$VERSION.zip.sha256")
echo "release  $OUT/ and $OUT.zip, the install page's files in $OUT-site/ (commit $COMMIT)"
grep "splfm-mini1-$VERSION.fwsc" "$OUT/SHA256SUMS"
