#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# fixtures/d3d11-views/build.sh [out dir, default out/d3d11-views]: views.c, a Direct3D 11 program of our own whose
# shaders see textures through views (they are written with ../d3d11-many/sm4.h: no shader
# compiler, no Wine), as a 64-bit Windows program, views.exe. Nothing it makes goes into the repository.
# Environment: MINGW (llvm-mingw folder).
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd); out=${1:-$here/../../out/d3d11-views}; mkdir -p "$out"
MINGW=${MINGW:-$HOME/tools/llvm-mingw-20261117-ucrt-ubuntu-22.04-x86_64}
[ -x "$MINGW/bin/x86_64-w64-mingw32-clang" ] || { echo "fixtures/d3d11-views: no llvm-mingw at MINGW=$MINGW (tools/setup-toolchain.sh mingw)" >&2; exit 3; }
# (the exe is linked again only when a source is newer, so the lifted app stays current)
e=$out/views.exe
if [ ! -f "$e" ] || [ ! "$e" -nt "$here/views.c" ] || [ ! "$e" -nt "$here/../d3d11-many/sm4.h" ] || [ ! "$e" -nt "$here/build.sh" ]; then
  "$MINGW/bin/x86_64-w64-mingw32-clang" -O2 -Wall -Wextra -Wno-unused-function "$here/views.c" -o "$e" -ld3d11 -ldxgi -ldxguid -luuid
fi
echo "$e"
