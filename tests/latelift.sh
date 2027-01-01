#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# A program that unpacks itself as it starts (fixtures/late-lift, our own): the code it made is translated as it runs
# (LATE=1, tools/late-lift.sh), and the output is what Windows gives. CC32: a clang for i686-w64-mingw32
set -euo pipefail
R=$(cd "$(dirname "$0")/.." && pwd); d=$(mktemp -d); trap 'rm -rf "$d"' EXIT
CC32=${CC32:-i686-w64-mingw32-clang}; command -v "$CC32" >/dev/null || { echo "latelift: skipped, no $CC32"; exit 0; }
"$CC32" -O1 -ffreestanding -fno-stack-protector -fno-builtin -nostdlib -Wl,--entry=_start -Wl,--subsystem,console -Wl,--disable-dynamicbase "$R/fixtures/late-lift/packed.c" -o "$d/packed.exe" -lkernel32
python3 -I "$R/fixtures/late-lift/pack.py" "$d/packed.exe" > /dev/null
LATE=1 "$R/tools/build-app.sh" "$d/packed.exe" "$d/out" > "$d/build.log" 2>&1 || { tail -20 "$d/build.log"; exit 1; }
"${NODE:-node}" "$R/web/run-node.mjs" "$d/out/app.wasm" "$d/packed.exe" > "$d/run.txt" 2> "$d/err.txt" || { cat "$d/run.txt" "$d/err.txt"; exit 1; }
diff <(tr -d '\r' < "$d/run.txt") "$R/fixtures/late-lift/expected.txt"
grep -q "translated the code at" "$d/err.txt"
echo "latelift: ok"
