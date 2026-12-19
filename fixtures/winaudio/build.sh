#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# fixtures/winaudio/build.sh [out dir, default out/winaudio]: winaudio.exe, a 32-bit Windows program that drives
# winmm's wave output, DirectSound 8 and msacm32 (tests/run.sh winaudio). Environment: MINGW (llvm-mingw folder).
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd); out=${1:-$here/../../out/winaudio}; mkdir -p "$out"
MINGW=${MINGW:-$HOME/tools/llvm-mingw-20261117-ucrt-ubuntu-22.04-x86_64}
"$MINGW/bin/i686-w64-mingw32-clang" -O1 -Wall "$here/winaudio.c" -o "$out/winaudio.exe" -lwinmm -ldsound -lole32 -lmsacm32 -luser32
echo "$out/winaudio.exe"
