#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# fixtures/streams/build.sh [out dir, default out/streams]: streams64.exe and streams32.exe, as tests/widths.sh makes them, for
# Windows itself (.github/workflows/answers-windows.yml). Environment: MINGW (llvm-mingw folder).
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd); out=${1:-$here/../../out/streams}; mkdir -p "$out"
MINGW=${MINGW:-$HOME/tools/llvm-mingw-20261117-ucrt-ubuntu-22.04-x86_64}
for w in 64 32; do
  "$MINGW/bin/$([ $w = 64 ] && echo x86_64 || echo i686)-w64-mingw32-clang" -O2 -Wall -Wextra "$here/streams.c" -o "$out/streams$w.exe" -lws2_32
done
echo "$out/streams64.exe $out/streams32.exe"
