#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# fixtures/smallcalls/build.sh [out dir, default out/smallcalls]: smallcalls.exe and smallcalls32.exe, a 64-bit and a
# 32-bit Windows program that calls nine small functions and prints their answers (tests/run.sh smallcalls). Environment: MINGW (llvm-mingw folder).
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd); out=${1:-$here/../../out/smallcalls}; mkdir -p "$out"
MINGW=${MINGW:-$HOME/tools/llvm-mingw-20261117-ucrt-ubuntu-22.04-x86_64}
"$MINGW/bin/x86_64-w64-mingw32-clang" -O2 -Wno-format "$here/smallcalls.c" -o "$out/smallcalls.exe" -luser32
"$MINGW/bin/i686-w64-mingw32-clang" -O2 -Wno-format "$here/smallcalls.c" -o "$out/smallcalls32.exe" -luser32 -lgdi32 -ldinput -ldxguid
echo "$out/smallcalls.exe $out/smallcalls32.exe"
