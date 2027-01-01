#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Spike: fixtures/interp, our own library whose flow does not follow calls and returns, interpreted (INTERP=<tiny386>)
set -euo pipefail
R=$(cd "$(dirname "$0")/.." && pwd); d=$(mktemp -d); trap 'rm -rf "$d"' EXIT
CC32=${CC32:-i686-w64-mingw32-clang}; [ -n "${INTERP:-}" ] && command -v "$CC32" >/dev/null || { echo "interp: skipped, INTERP or $CC32 missing"; exit 0; }
F="-O2 -ffreestanding -fno-stack-protector -fno-builtin -nostdlib"
"$CC32" $F -shared -Wl,--entry=_DllMainCRTStartup@12 "$R/fixtures/interp/maze.c" -o "$d/maze.dll"
"$CC32" $F -Wl,--entry=_start -Wl,--subsystem,console -Wl,--disable-dynamicbase "$R/fixtures/interp/main.c" -o "$d/main.exe" -lkernel32
LOAD="$d/maze.dll=maze.dll" "$R/tools/build-app.sh" "$d/main.exe" "$d/out" > "$d/build.log" 2>&1 || { tail -20 "$d/build.log"; exit 1; }
SW_INTERP=maze.dll "${NODE:-node}" "$R/web/run-node.mjs" "$d/out/app.wasm" "$d/main.exe" 2>/dev/null | tr -d '\r' > "$d/run.txt"
grep -qx "twisty 705082704" "$d/run.txt" && grep -qx "bench 1571591188" "$d/run.txt" || { cat "$d/run.txt"; exit 1; }
echo "interp: ok"
