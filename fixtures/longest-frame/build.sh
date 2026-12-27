#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# fixtures/longest-frame/build.sh [out dir, default out/longest-frame]: frames.c as a 32-bit Windows program,
# frames.exe, and as a 64-bit one, frames64.exe. Nothing it makes goes into the repository. Environment: MINGW (llvm-mingw folder).
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd); out=${1:-$here/../../out/longest-frame}; mkdir -p "$out"
MINGW=${MINGW:-$HOME/tools/llvm-mingw-20261117-ucrt-ubuntu-22.04-x86_64}
[ -x "$MINGW/bin/i686-w64-mingw32-clang" ] || { echo "fixtures/longest-frame: no llvm-mingw at MINGW=$MINGW (tools/setup-toolchain.sh mingw)" >&2; exit 3; }
for a in i686: x86_64:64; do
  e=$out/frames${a#*:}.exe
  if [ ! -f "$e" ] || [ ! "$e" -nt "$here/frames.c" ] || [ ! "$e" -nt "$here/build.sh" ]; then
    "$MINGW/bin/${a%:*}-w64-mingw32-clang" -O2 -Wall -Wextra "$here/frames.c" -o "$e" -ld3d11 -ldxgi -ldxguid -luuid -luser32 -lgdi32 -lwinmm -lws2_32
  fi
  echo "$e"
done
