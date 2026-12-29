#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# fixtures/dinput64/build.sh [out dir, default out/dinput64]: dinput64.exe, a 64-bit Windows program. Environment: MINGW.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd); out=${1:-$here/../../out/dinput64}; mkdir -p "$out"
MINGW=${MINGW:-$HOME/tools/llvm-mingw-20261117-ucrt-ubuntu-22.04-x86_64}
"$MINGW/bin/x86_64-w64-mingw32-clang" -O1 -Wall "$here/dinput64.c" -o "$out/dinput64.exe" -static -luser32 -ldinput8 -ldxguid
echo "$out/dinput64.exe"
