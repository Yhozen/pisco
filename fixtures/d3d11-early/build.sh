#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# fixtures/d3d11-early/build.sh [out dir, default out/d3d11-early]: early.c, a Direct3D 11 program of our own whose
# pixel shaders count behind a wall with and without [earlydepthstencil] (written with ../d3d11-many/sm4.h: no shader
# compiler), as a 64-bit and a 32-bit Windows program, early64.exe and early32.exe. Nothing it makes goes into the
# repository. Environment: MINGW (llvm-mingw folder).
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd); out=${1:-$here/../../out/d3d11-early}; mkdir -p "$out"
MINGW=${MINGW:-$HOME/tools/llvm-mingw-20261117-ucrt-ubuntu-22.04-x86_64}
[ -x "$MINGW/bin/i686-w64-mingw32-clang" ] || { echo "fixtures/d3d11-early: no llvm-mingw at MINGW=$MINGW (tools/setup-toolchain.sh mingw)" >&2; exit 3; }
# (an exe is linked again only when a source is newer, so the lifted apps stay current)
for a in x86_64:64 i686:32; do
  e=$out/early${a##*:}.exe
  if [ -f "$e" ] && [ "$e" -nt "$here/early.c" ] && [ "$e" -nt "$here/../d3d11-many/sm4.h" ] && [ "$e" -nt "$here/build.sh" ]; then continue; fi
  "$MINGW/bin/${a%%:*}-w64-mingw32-clang" -O2 -Wall -Wextra -Wno-unused-function "$here/early.c" -o "$e" -ld3d11 -ldxgi -ldxguid -luuid
done
echo "$out/early64.exe $out/early32.exe"
