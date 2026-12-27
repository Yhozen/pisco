#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# fixtures/desktop32/build.sh [out dir, default out/desktop32]: desktop32.exe, a 32-bit Windows program.
# Environment: MINGW.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd); out=${1:-$here/../../out/desktop32}; mkdir -p "$out"
MINGW=${MINGW:-$HOME/tools/llvm-mingw-20261117-ucrt-ubuntu-22.04-x86_64}
"$MINGW/bin/i686-w64-mingw32-clang" -O1 -Wall "$here/desktop32.c" -o "$out/desktop32.exe" -static \
  -luser32 -lgdi32 -lole32 -lsetupapi -lhid -luserenv -ldinput8 -ldxguid
echo "$out/desktop32.exe"
