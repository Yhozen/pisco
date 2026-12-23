#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# fixtures/d3d11-queries/build.sh [out dir, default out/d3d11-queries]: queries.c, a Direct3D 11 program of our own that
# asks for queries' answers in many ways, and reads.c, one that reads buffers back in many ways (their shaders written
# by ../d3d11-many/sm4.h: no shader compiler, no Wine), each as a 64-bit and a 32-bit Windows program: queries64.exe,
# queries32.exe, reads64.exe and reads32.exe. Nothing it makes goes into the
# repository. Environment: MINGW (llvm-mingw folder).
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd); out=${1:-$here/../../out/d3d11-queries}; mkdir -p "$out"
MINGW=${MINGW:-$HOME/tools/llvm-mingw-20261117-ucrt-ubuntu-22.04-x86_64}
[ -x "$MINGW/bin/i686-w64-mingw32-clang" ] || { echo "fixtures/d3d11-queries: no llvm-mingw at MINGW=$MINGW (tools/setup-toolchain.sh mingw)" >&2; exit 3; }
# (an exe is linked again only when a source is newer, so the lifted apps stay current)
for p in queries reads; do for a in x86_64:64 i686:32; do
  e=$out/$p${a##*:}.exe
  if [ -f "$e" ] && [ "$e" -nt "$here/$p.c" ] && [ "$e" -nt "$here/../d3d11-many/sm4.h" ] && [ "$e" -nt "$here/build.sh" ]; then continue; fi
  "$MINGW/bin/${a%%:*}-w64-mingw32-clang" -O2 -Wall -Wextra -Wno-unused-function "$here/$p.c" -o "$e" -ld3d11 -ldxgi -ldxguid -luuid -luser32 -lgdi32
done; done
echo "$out/queries64.exe $out/queries32.exe $out/reads64.exe $out/reads32.exe"
