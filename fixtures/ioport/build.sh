#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# fixtures/ioport/build.sh [out dir, default out/ioport]: ioport.c as a 32-bit Windows program, ioport.exe, and as a 64-bit
# one, ioport64.exe. Nothing it makes goes into the repository. Environment: MINGW (llvm-mingw folder).
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd); out=${1:-$here/../../out/ioport}; mkdir -p "$out"
MINGW=${MINGW:-$HOME/tools/llvm-mingw-20261117-ucrt-ubuntu-22.04-x86_64}
[ -x "$MINGW/bin/i686-w64-mingw32-clang" ] || { echo "fixtures/ioport: no llvm-mingw at MINGW=$MINGW (tools/setup-toolchain.sh mingw)" >&2; exit 3; }
for a in i686: x86_64:64; do
  e=$out/ioport${a#*:}.exe
  if [ ! -f "$e" ] || [ ! "$e" -nt "$here/ioport.c" ] || [ ! "$e" -nt "$here/build.sh" ]; then
    "$MINGW/bin/${a%:*}-w64-mingw32-clang" -O2 -Wall -Wextra "$here/ioport.c" -o "$e" -lws2_32
  fi
  echo "$e"
done
