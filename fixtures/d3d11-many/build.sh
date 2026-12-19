#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# fixtures/d3d11-many/build.sh [out dir, default out/d3d11-many]: many.c, a Direct3D 11 program of our own that makes
# its shaders itself (sm4.h: no shader compiler, no Wine), as a 64-bit and a 32-bit Windows program: many64.exe and
# many32.exe; and swap12.c (what DXGI answers a Direct3D 12 app: no shaders either), a 64-bit program: swap12.exe.
# Nothing it makes goes into the repository. Environment: MINGW (llvm-mingw folder).
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd); out=${1:-$here/../../out/d3d11-many}; mkdir -p "$out"
MINGW=${MINGW:-$HOME/tools/llvm-mingw-20261117-ucrt-ubuntu-22.04-x86_64}
[ -x "$MINGW/bin/i686-w64-mingw32-clang" ] || { echo "fixtures/d3d11-many: no llvm-mingw at MINGW=$MINGW (tools/setup-toolchain.sh mingw)" >&2; exit 3; }
# (an exe is linked again only when a source is newer, so the lifted apps stay current)
for a in x86_64:64 i686:32; do
  e=$out/many${a##*:}.exe
  if [ -f "$e" ] && [ "$e" -nt "$here/many.c" ] && [ "$e" -nt "$here/sm4.h" ] && [ "$e" -nt "$here/build.sh" ]; then continue; fi
  "$MINGW/bin/${a%%:*}-w64-mingw32-clang" -O2 -Wall -Wextra "$here/many.c" -o "$e" -ld3d11 -ldxgi -ldxguid -luuid -luser32 -lgdi32
done
e=$out/swap12.exe
if [ ! -f "$e" ] || [ ! "$e" -nt "$here/swap12.c" ] || [ ! "$e" -nt "$here/build.sh" ]; then
  "$MINGW/bin/x86_64-w64-mingw32-clang" -O2 -Wall -Wextra "$here/swap12.c" -o "$e" -ld3d12 -ldxgi -ldxguid -luuid -luser32 -lgdi32
fi
echo "$out/many64.exe $out/many32.exe $out/swap12.exe"
