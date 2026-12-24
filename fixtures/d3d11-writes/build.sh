#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# fixtures/d3d11-writes/build.sh [out dir, default out/d3d11-writes]: writes.c, a Direct3D 11 program of our own whose
# pixel shaders write buffers that its next draws read (writes.asm: no shader compiler, no Wine), as a 64-bit Windows
# program, writes.exe. Nothing it makes goes into the repository.
# Environment: MINGW (llvm-mingw folder). Needs node (writes.asm's shaders).
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd); out=${1:-$here/../../out/d3d11-writes}; mkdir -p "$out"
MINGW=${MINGW:-$HOME/tools/llvm-mingw-20261117-ucrt-ubuntu-22.04-x86_64}
[ -x "$MINGW/bin/x86_64-w64-mingw32-clang" ] || { echo "fixtures/d3d11-writes: no llvm-mingw at MINGW=$MINGW (tools/setup-toolchain.sh mingw)" >&2; exit 3; }
# (the exe is linked again only when a source is newer, so the lifted app stays current)
e=$out/writes.exe; old=
for f in "$here"/writes.c "$here"/writes.asm "$here"/build.sh "$here"/../d3d11-draws/header.mjs "$here"/../../tools/dxbc-wgsl/dxbc-asm.mjs; do [ "$e" -nt "$f" ] || old=1; done
if [ -n "$old" ]; then
  node "$here/../d3d11-draws/header.mjs" "$here/writes.asm" vs_cover_code vs_points_code vs_numbers_code ps_write_code ps_write_early_code ps_vertices_code ps_indices_code ps_args_code ps_read_code ps_both_code ps_tag_code > "$out/writes.h"
  "$MINGW/bin/x86_64-w64-mingw32-clang" -O2 -fno-vectorize -fno-slp-vectorize -Wall -Wextra -I"$out" "$here/writes.c" -o "$e" -ld3d11 -ldxgi -ldxguid -luuid
fi
echo "$e"
