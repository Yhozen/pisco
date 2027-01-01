#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Spike: fixtures/upx, our own program packed with UPX (UPX_BIN=<upx>), run with the interpreter (INTERP=<tiny386>) for
# what unpacking makes
set -euo pipefail
R=$(cd "$(dirname "$0")/.." && pwd); d=$(mktemp -d); trap 'rm -rf "$d"' EXIT
CC32=${CC32:-i686-w64-mingw32-clang}; U=${UPX_BIN:-upx}
unset UPX   # upx reads UPX as its own options
[ -n "${INTERP:-}" ] && command -v "$CC32" >/dev/null && command -v "$U" >/dev/null || { echo "upx: skipped, INTERP, upx or $CC32 missing"; exit 0; }
"$CC32" -O2 -static -Wl,--disable-dynamicbase "$R/fixtures/upx/w.c" -o "$d/plain.exe"
"$U" -q -o "$d/packed.exe" "$d/plain.exe" > /dev/null
"$R/tools/build-app.sh" "$d/packed.exe" "$d/out" > "$d/build.log" 2>&1 || { tail -20 "$d/build.log"; exit 1; }
SW_INTERP_ANY=1 "${NODE:-node}" "$R/web/run-node.mjs" "$d/out/app.wasm" "$d/packed.exe" 2>/dev/null | tr -d '\r' > "$d/run.txt"
echo 'packed program: min 172 max 16776842 sum 630.993596' | diff "$d/run.txt" -
echo "upx: ok"
