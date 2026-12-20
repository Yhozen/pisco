#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# fixtures/waits/build.sh [out dir, default out/waits]: waits.c as a 32-bit Windows program, waits.exe, and as a 64-bit
# one, waits64.exe. Nothing it makes goes into the repository. Environment: MINGW (llvm-mingw folder).
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd); out=${1:-$here/../../out/waits}; mkdir -p "$out"
MINGW=${MINGW:-$HOME/tools/llvm-mingw-20261117-ucrt-ubuntu-22.04-x86_64}
[ -x "$MINGW/bin/i686-w64-mingw32-clang" ] || { echo "fixtures/waits: no llvm-mingw at MINGW=$MINGW (tools/setup-toolchain.sh mingw)" >&2; exit 3; }
for a in i686: x86_64:64; do
  e=$out/waits${a#*:}.exe
  if [ ! -f "$e" ] || [ ! "$e" -nt "$here/waits.c" ] || [ ! "$e" -nt "$here/build.sh" ]; then
    "$MINGW/bin/${a%:*}-w64-mingw32-clang" -O2 -Wall -Wextra "$here/waits.c" -o "$e"
  fi
  echo "$e"
done
