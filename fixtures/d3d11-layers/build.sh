#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# fixtures/d3d11-layers/build.sh [out dir, default out/d3d11-layers]: layers.c, a Direct3D 11 program of our own whose
# shaders choose the layer of the target (layers.asm, and faces.c's in faces.asm: no shader compiler, no Wine), as a 64-bit Windows program,
# layers.exe. Nothing it makes goes into the repository.
# Environment: MINGW (llvm-mingw folder). Needs node (layers.asm's shaders).
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd); out=${1:-$here/../../out/d3d11-layers}; mkdir -p "$out"
MINGW=${MINGW:-$HOME/tools/llvm-mingw-20261117-ucrt-ubuntu-22.04-x86_64}
[ -x "$MINGW/bin/x86_64-w64-mingw32-clang" ] || { echo "fixtures/d3d11-layers: no llvm-mingw at MINGW=$MINGW (tools/setup-toolchain.sh mingw)" >&2; exit 3; }
# (the exe is linked again only when a source is newer, so the lifted app stays current)
e=$out/layers.exe; old=
for f in "$here"/layers.c "$here"/layers.asm "$here"/faces.c "$here"/faces.asm "$here"/build.sh "$here"/../d3d11-draws/header.mjs "$here"/../../tools/dxbc-wgsl/dxbc-asm.mjs; do [ "$e" -nt "$f" ] || old=1; done
if [ -n "$old" ]; then
  node "$here/../d3d11-draws/header.mjs" "$here/layers.asm" vs_code vs_gs_code vs_buffers_code pass_code pass4_code adds_code turns_code ps_code ps_two_code ps_early_code vs_plain_code ps_plain_code > "$out/layers.h"
  node "$here/../d3d11-draws/header.mjs" "$here/faces.asm" vs_face_code vs_two_code vs_seven_code vs_none_code ps_spots_code ps_pairs_code ps_columns_code ps_deep_code ps_colour_code vs_screen_code ps_read_code ps_one_code ps_count_code > "$out/faces.h"
  "$MINGW/bin/x86_64-w64-mingw32-clang" -O2 -fno-vectorize -fno-slp-vectorize -Wall -Wextra -I"$out" "$here/layers.c" -o "$e" -ld3d11 -ldxgi -ldxguid -luuid
fi
echo "$e"
