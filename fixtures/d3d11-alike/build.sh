#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# fixtures/d3d11-alike/build.sh [out dir, default out/d3d11-alike]: alike.c, a Direct3D 11 program of our own that draws
# where the depth is equal to another vertex shader's (alike.asm: no shader compiler, no Wine), as a 64-bit Windows
# program, alike.exe. Nothing it makes goes into the repository.
# Environment: MINGW (llvm-mingw folder). Needs node (alike.asm's shaders).
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd); out=${1:-$here/../../out/d3d11-alike}; mkdir -p "$out"
MINGW=${MINGW:-$HOME/tools/llvm-mingw-20261117-ucrt-ubuntu-22.04-x86_64}
[ -x "$MINGW/bin/x86_64-w64-mingw32-clang" ] || { echo "fixtures/d3d11-alike: no llvm-mingw at MINGW=$MINGW (tools/setup-toolchain.sh mingw)" >&2; exit 3; }
# (the exe is linked again only when a source is newer, so the lifted app stays current)
e=$out/alike.exe; old=
for f in "$here"/alike.c "$here"/alike.asm "$here"/build.sh "$here"/../d3d11-draws/header.mjs "$here"/../../tools/dxbc-wgsl/dxbc-asm.mjs; do [ "$e" -nt "$f" ] || old=1; done
if [ -n "$old" ]; then
  node "$here/../d3d11-draws/header.mjs" "$here/alike.asm" mad_code column_code camera_code ps_code > "$out/alike.h"
  "$MINGW/bin/x86_64-w64-mingw32-clang" -O2 -fno-vectorize -fno-slp-vectorize -Wall -Wextra -I"$out" "$here/alike.c" -o "$e" -ld3d11 -ldxgi -ldxguid -luuid
fi
echo "$e"
