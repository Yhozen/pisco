#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# fixtures/sdl64/build.sh [out dir, default out/sdl64]: sdl64.exe, a 64-bit Windows program that asks what
# SDL2 asks at its start (tests/run.sh sdl64). Environment: MINGW (llvm-mingw folder).
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd); out=${1:-$here/../../out/sdl64}; mkdir -p "$out"
MINGW=${MINGW:-$HOME/tools/llvm-mingw-20261117-ucrt-ubuntu-22.04-x86_64}
[ -x "$MINGW/bin/x86_64-w64-mingw32-clang" ] || { echo "fixtures/sdl64: no llvm-mingw at MINGW=$MINGW (tools/setup-toolchain.sh mingw)" >&2; exit 3; }
"$MINGW/bin/x86_64-w64-mingw32-clang" -O2 "$here/sdl64.c" -o "$out/sdl64.exe" -lole32 -lksuser -lgdi32 -luser32
echo "$out/sdl64.exe"
