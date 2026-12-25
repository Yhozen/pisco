#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# fixtures/d3d11-targetless/build.sh [out dir, default out/d3d11-targetless]: targetless.c, a Direct3D 11 program of our own that
# draws without a render target, and reads what it writes (targetless.asm: no shader compiler, no Wine), as a 64-bit
# Windows program, targetless.exe. Nothing it makes goes into the repository.
# Environment: MINGW (llvm-mingw folder). Needs node (targetless.asm's shaders).
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd); out=${1:-$here/../../out/d3d11-targetless}; mkdir -p "$out"
MINGW=${MINGW:-$HOME/tools/llvm-mingw-20261117-ucrt-ubuntu-22.04-x86_64}
[ -x "$MINGW/bin/x86_64-w64-mingw32-clang" ] || { echo "fixtures/d3d11-targetless: no llvm-mingw at MINGW=$MINGW (tools/setup-toolchain.sh mingw)" >&2; exit 3; }
# (the exe is linked again only when a source is newer, so the lifted app stays current)
e=$out/targetless.exe; old=
for f in "$here"/targetless.c "$here"/targetless.asm "$here"/build.sh "$here"/../d3d11-draws/header.mjs "$here"/../../tools/dxbc-wgsl/dxbc-asm.mjs; do [ "$e" -nt "$f" ] || old=1; done
if [ -n "$old" ]; then
  node "$here/../d3d11-draws/header.mjs" "$here/targetless.asm" vs_cover_code ps_items_code ps_two_code ps_carry_code ps_count_code ps_typed_code ps_plus_code ps_image_code ps_whole_code ps_voxels_code ps_most_code ps_fill_code ps_show_code ps_show_whole_code ps_show_volume_code ps_show_array_code ps_both_code ps_compared_code cs_twice_code cs_copied_code vs_layered_code ps_thrice_code ps_thrice_most_code ps_deep_code ps_deep_fill_code ps_more_code ps_pair_code cs_more_code > "$out/targetless.h"
  "$MINGW/bin/x86_64-w64-mingw32-clang" -O2 -fno-vectorize -fno-slp-vectorize -Wall -Wextra -I"$out" "$here/targetless.c" -o "$e" -ld3d11 -ldxgi -ldxguid -luuid
fi
echo "$e"
