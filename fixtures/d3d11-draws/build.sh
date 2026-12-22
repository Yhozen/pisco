#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# fixtures/d3d11-draws/build.sh [out dir, default out/d3d11-draws]: draws.c as a 32-bit Windows program, draws.exe.
# Nothing it makes goes into the repository. Environment: MINGW (llvm-mingw folder). Needs node (pull.asm's shaders).
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd); out=${1:-$here/../../out/d3d11-draws}; mkdir -p "$out"
MINGW=${MINGW:-$HOME/tools/llvm-mingw-20261117-ucrt-ubuntu-22.04-x86_64}
[ -x "$MINGW/bin/i686-w64-mingw32-clang" ] || { echo "fixtures/d3d11-draws: no llvm-mingw at MINGW=$MINGW (tools/setup-toolchain.sh mingw)" >&2; exit 3; }
e=$out/draws.exe
if [ ! -f "$e" ] || [ ! "$e" -nt "$here/pull.asm" ] || [ ! "$e" -nt "$here/../../tools/dxbc-wgsl/dxbc-asm.mjs" ] || [ ! "$e" -nt "$here/draws.c" ] || [ ! "$e" -nt "$here/../d3d11-many/sm4.h" ] || [ ! "$e" -nt "$here/build.sh" ]; then
  node "$here/header.mjs" pull_vs_code pull_ps_code > "$out/pull.h"
  "$MINGW/bin/i686-w64-mingw32-clang" -O2 -Wall -Wextra -Wno-unused-function -I"$out" "$here/draws.c" -o "$e" -ld3d11 -ldxgi -ldxguid -luuid -luser32 -lgdi32
fi
echo "$e"
