#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# fixtures/d3d9/build.sh [out dir, default out/d3d9]: three 32-bit Windows programs that draw with Direct3D 9's fixed
# function (no shader compiler needed): d3d9scene.exe (scene.c: tests/gfx/picture.sh), d3d9draws.exe (draws.c, a
# benchmark) and d3d9interval.exe (interval.c: tests/gfx/d3d9-interval.sh). No C runtime of their own: their C
# functions come from msvcrt.dll, as fixtures/crt32's do. Nothing it makes goes into the repository.
# Environment: MINGW.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd); out=${1:-$here/../../out/d3d9}; mkdir -p "$out"
MINGW=${MINGW:-$HOME/tools/llvm-mingw-20261117-ucrt-ubuntu-22.04-x86_64}; CC=$MINGW/bin/i686-w64-mingw32-clang
[ -x "$CC" ] || { echo "fixtures/d3d9: no llvm-mingw at MINGW=$MINGW (tools/setup-toolchain.sh mingw)" >&2; exit 3; }
# (an exe is linked again only when its source is newer, so the lifted apps stay current)
for p in scene draws interval; do
  e=$out/d3d9$p.exe
  if [ -f "$e" ] && [ "$e" -nt "$here/$p.c" ] && [ "$e" -nt "$here/build.sh" ]; then continue; fi
  "$CC" -O1 -Wall -ffreestanding -fno-stack-protector -fno-builtin -nostdlib -Wl,--entry=_start -Wl,--subsystem,console \
    "$here/$p.c" -o "$e" -ld3d9 -luser32 -lkernel32 -lmsvcrt-os "$("$CC" -print-libgcc-file-name)"
done
echo "$out/d3d9scene.exe $out/d3d9draws.exe $out/d3d9interval.exe"
