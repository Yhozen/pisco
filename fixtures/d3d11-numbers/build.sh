#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# fixtures/d3d11-numbers/build.sh [out dir, default out/d3d11-numbers]: numbers.c, a Direct3D 11 program of our own whose
# vertex shaders say the numbers of their vertex and instance (numbers.asm: no shader compiler, no Wine), as a 64-bit
# Windows program, numbers.exe. Nothing it makes goes into the repository.
# Environment: MINGW (llvm-mingw folder). Needs node (numbers.asm's shaders).
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd); out=${1:-$here/../../out/d3d11-numbers}; mkdir -p "$out"
MINGW=${MINGW:-$HOME/tools/llvm-mingw-20261117-ucrt-ubuntu-22.04-x86_64}
[ -x "$MINGW/bin/x86_64-w64-mingw32-clang" ] || { echo "fixtures/d3d11-numbers: no llvm-mingw at MINGW=$MINGW (tools/setup-toolchain.sh mingw)" >&2; exit 3; }
# (the exe is linked again only when a source is newer, so the lifted app stays current)
e=$out/numbers.exe; old=
for f in "$here"/numbers.c "$here"/numbers.asm "$here"/build.sh "$here"/../d3d11-draws/header.mjs "$here"/../../tools/dxbc-wgsl/dxbc-asm.mjs; do [ "$e" -nt "$f" ] || old=1; done
if [ -n "$old" ]; then
  node "$here/../d3d11-draws/header.mjs" "$here/numbers.asm" vs_code vs_none_code vs_only_code vs_kinds_code ps_code ps_bits_code vs_place_code ps_one_code ps_alone_code ps_four_code vs_many_code ps_ways_code > "$out/numbers.h"
  "$MINGW/bin/x86_64-w64-mingw32-clang" -O2 -fno-vectorize -fno-slp-vectorize -Wall -Wextra -I"$out" "$here/numbers.c" -o "$e" -ld3d11 -ldxgi -ldxguid -luuid
fi
echo "$e"
