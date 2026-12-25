#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# fixtures/d3d11-geometry/build.sh [out dir, default out/d3d11-geometry]: geometry.c, a Direct3D 11 program of our own whose
# geometry shaders make triangles of triangles and lines (geometry.asm: no shader compiler, no Wine), as a 64-bit Windows program,
# geometry.exe. Nothing it makes goes into the repository.
# Environment: MINGW (llvm-mingw folder). Needs node (geometry.asm's shaders).
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd); out=${1:-$here/../../out/d3d11-geometry}; mkdir -p "$out"
MINGW=${MINGW:-$HOME/tools/llvm-mingw-20261117-ucrt-ubuntu-22.04-x86_64}
[ -x "$MINGW/bin/x86_64-w64-mingw32-clang" ] || { echo "fixtures/d3d11-geometry: no llvm-mingw at MINGW=$MINGW (tools/setup-toolchain.sh mingw)" >&2; exit 3; }
# (the exe is linked again only when a source is newer, so the lifted app stays current)
e=$out/geometry.exe; old=
for f in "$here"/geometry.c "$here"/geometry.asm "$here"/build.sh "$here"/../d3d11-draws/header.mjs "$here"/../../tools/dxbc-wgsl/dxbc-asm.mjs; do [ "$e" -nt "$f" ] || old=1; done
if [ -n "$old" ]; then
  node "$here/../d3d11-draws/header.mjs" "$here/geometry.asm" vs_code copies_code slices_code mixed_code lines_code twice_code passed_code counted_code points_code ps_code ps_own_code ps_shared_code > "$out/geometry.h"
  "$MINGW/bin/x86_64-w64-mingw32-clang" -O2 -fno-vectorize -fno-slp-vectorize -Wall -Wextra -I"$out" "$here/geometry.c" -o "$e" -ld3d11 -ldxgi -ldxguid -luuid
fi
echo "$e"
