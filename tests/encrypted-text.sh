#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Spike: fixtures/encrypted-text, our own program whose functions are encrypted on disk in .text and called directly.
# LIFTER_SKIP leaves the range to run time, where the interpreter (INTERP=<tiny386>) runs it
set -euo pipefail
R=$(cd "$(dirname "$0")/.." && pwd); d=$(mktemp -d); trap 'rm -rf "$d"' EXIT
CC32=${CC32:-i686-w64-mingw32-clang}; [ -n "${INTERP:-}" ] && command -v "$CC32" >/dev/null || { echo "encrypted-text: skipped, INTERP or $CC32 missing"; exit 0; }
"$CC32" -O1 -ffreestanding -fno-stack-protector -fno-builtin -nostdlib -Wl,--entry=_start -Wl,--subsystem,console -Wl,--disable-dynamicbase "$R/fixtures/encrypted-text/inline.c" -o "$d/inline.exe" -lkernel32
range=$(python3 -I "$R/fixtures/encrypted-text/pack.py" "$d/inline.exe")
LIFTER_SKIP=$range "$R/tools/build-app.sh" "$d/inline.exe" "$d/out" > "$d/build.log" 2>&1 || { tail -20 "$d/build.log"; exit 1; }
SW_INTERP_ANY=1 "${NODE:-node}" "$R/web/run-node.mjs" "$d/out/app.wasm" "$d/inline.exe" 2>/dev/null | tr -d '\r' > "$d/run.txt"
printf 'stub: unpacked\nhidden: running\n1018904365\nstub: back\n' | diff "$d/run.txt" -
echo "encrypted-text: ok"
