#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# fixtures/d3d12/build.sh [out dir, default out/d3d12]: copy.c, lists.c, objects.c, patches.c, rows.c, sm6.c, groups.c, rays.c and pipeline.c, Direct3D 12 programs of our own
# (lists.c writes its shaders with ../d3d11-many/sm4.h: no shader compiler), as 64-bit Windows programs, <name>.exe.
# Nothing it makes goes into the repository. Environment: MINGW (llvm-mingw folder).
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd); out=${1:-$here/../../out/d3d12}; mkdir -p "$out"
MINGW=${MINGW:-$HOME/tools/llvm-mingw-20261117-ucrt-ubuntu-22.04-x86_64}
[ -x "$MINGW/bin/x86_64-w64-mingw32-clang" ] || { echo "fixtures/d3d12: no llvm-mingw at MINGW=$MINGW (tools/setup-toolchain.sh mingw)" >&2; exit 3; }
# (an exe is linked again only when a source is newer, so the lifted apps stay current)
for p in copy lists objects patches rows sm6 groups rays pipeline; do
  e=$out/$p.exe
  if [ -f "$e" ] && [ "$e" -nt "$here/$p.c" ] && [ "$e" -nt "$here/../d3d11-many/sm4.h" ] && [ "$e" -nt "$here/build.sh" ]; then continue; fi
  "$MINGW/bin/x86_64-w64-mingw32-clang" -O2 -Wall -Wextra -Wno-unused-function "$here/$p.c" -o "$e" -ld3d12 -ldxgi -ldxguid -luuid
done
echo "$out/copy.exe $out/lists.exe $out/objects.exe $out/patches.exe $out/rows.exe $out/sm6.exe $out/groups.exe $out/rays.exe $out/pipeline.exe"
