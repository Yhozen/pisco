#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# fixtures/saves/build.sh [out dir, default out/saves]: saves.exe, a 64-bit Windows program that counts its runs in
# files the host keeps (tests/saves.sh). Environment: MINGW (llvm-mingw folder).
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd); out=${1:-$here/../../out/saves}; mkdir -p "$out/game"
MINGW=${MINGW:-$HOME/tools/llvm-mingw-20261117-ucrt-ubuntu-22.04-x86_64}
"$MINGW/bin/x86_64-w64-mingw32-clang" -O2 "$here/saves.c" -o "$out/game/saves.exe"
echo "$out/game/saves.exe"
