#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# fixtures/registry-kept/build.sh [out dir, default out/registry-kept]: keys.c as a 32-bit Windows program,
# keys.exe, and as a 64-bit one, keys64.exe (tests/registry-kept.sh). Nothing it makes goes into the repository.
# Environment: MINGW (llvm-mingw folder).
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd); out=${1:-$here/../../out/registry-kept}; mkdir -p "$out"
MINGW=${MINGW:-$HOME/tools/llvm-mingw-20261117-ucrt-ubuntu-22.04-x86_64}
[ -x "$MINGW/bin/i686-w64-mingw32-clang" ] || { echo "fixtures/registry-kept: no llvm-mingw at MINGW=$MINGW (tools/setup-toolchain.sh mingw)" >&2; exit 3; }
for a in i686: x86_64:64; do
  e=$out/keys${a#*:}.exe
  if [ ! -f "$e" ] || [ ! "$e" -nt "$here/keys.c" ] || [ ! "$e" -nt "$here/build.sh" ]; then
    "$MINGW/bin/${a%:*}-w64-mingw32-clang" -O2 -Wall -Wextra "$here/keys.c" -o "$e" -ladvapi32
  fi
  echo "$e"
done
