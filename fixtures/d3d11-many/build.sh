#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# fixtures/d3d11-many/build.sh [out dir, default out/d3d11-many]: many.c, a Direct3D 11 program of our own that makes
# its shaders itself (sm4.h: no shader compiler, no Wine), as a 64-bit and a 32-bit Windows program: many64.exe and
# many32.exe; pools.c (a level's buffers: static pools, dynamic buffers, constants a draw), pools64.exe and
# pools32.exe; cbs.c (50,000 constant buffers, a fifth of them written), cbs64.exe and cbs32.exe; dyn.c (1,400
# dynamic vertex and index buffers, 83 MiB), dyn64.exe and dyn32.exe; offs.c (where a draw's constants are),
# offs64.exe and offs32.exe; moves.c, stays.c and clears.c (small default buffers written many times a
# frame; buffers cleared between draws), moves64.exe, moves32.exe, stays64.exe, stays32.exe, clears64.exe and clears32.exe; and swap12.c (what DXGI answers a Direct3D 12 app: no shaders either), a 64-bit program:
# swap12.exe; and record.c (what recording a frame costs the page: no test runs it), a 64-bit program: record.exe.
# Nothing it makes goes into the repository. Environment: MINGW (llvm-mingw folder).
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd); out=${1:-$here/../../out/d3d11-many}; mkdir -p "$out"
MINGW=${MINGW:-$HOME/tools/llvm-mingw-20261117-ucrt-ubuntu-22.04-x86_64}
[ -x "$MINGW/bin/i686-w64-mingw32-clang" ] || { echo "fixtures/d3d11-many: no llvm-mingw at MINGW=$MINGW (tools/setup-toolchain.sh mingw)" >&2; exit 3; }
# (an exe is linked again only when a source is newer, so the lifted apps stay current)
for p in many pools cbs dyn offs moves stays clears; do for a in x86_64:64 i686:32; do
  e=$out/$p${a##*:}.exe
  if [ -f "$e" ] && [ "$e" -nt "$here/$p.c" ] && { { [ $p != stays ] && [ $p != clears ]; } || [ "$e" -nt "$here/moves.c" ]; } && [ "$e" -nt "$here/sm4.h" ] && [ "$e" -nt "$here/late.h" ] && [ "$e" -nt "$here/build.sh" ]; then continue; fi
  "$MINGW/bin/${a%%:*}-w64-mingw32-clang" -O2 -Wall -Wextra "$here/$p.c" -o "$e" -ld3d11 -ldxgi -ldxguid -luuid -luser32 -lgdi32
done; done
e=$out/record.exe
if [ ! -f "$e" ] || [ ! "$e" -nt "$here/record.c" ] || [ ! "$e" -nt "$here/sm4.h" ] || [ ! "$e" -nt "$here/build.sh" ]; then
  "$MINGW/bin/x86_64-w64-mingw32-clang" -O2 -Wall "$here/record.c" -o "$e" -ld3d11 -ldxgi -ldxguid -luuid -luser32 -lgdi32
fi
e=$out/swap12.exe
if [ ! -f "$e" ] || [ ! "$e" -nt "$here/swap12.c" ] || [ ! "$e" -nt "$here/build.sh" ]; then
  "$MINGW/bin/x86_64-w64-mingw32-clang" -O2 -Wall -Wextra "$here/swap12.c" -o "$e" -ld3d12 -ldxgi -ldxguid -luuid -luser32 -lgdi32
fi
echo "$out/many64.exe $out/many32.exe $out/pools64.exe $out/pools32.exe $out/cbs64.exe $out/cbs32.exe $out/dyn64.exe $out/dyn32.exe $out/offs64.exe $out/offs32.exe $out/moves64.exe $out/moves32.exe $out/stays64.exe $out/stays32.exe $out/clears64.exe $out/clears32.exe $out/record.exe $out/swap12.exe"
