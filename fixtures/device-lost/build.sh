#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# fixtures/device-lost/build.sh [out dir, default out/device-lost]: three Windows programs that go on when the GPU's
# device is lost (tests/gfx/device-lost.sh): d3d11.exe (64-bit), d3d9.exe and opengl.exe (32-bit, no C runtime of their
# own: their C functions come from msvcrt.dll). Nothing it makes goes into the repository. Environment: MINGW.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd); out=${1:-$here/../../out/device-lost}; mkdir -p "$out"
MINGW=${MINGW:-$HOME/tools/llvm-mingw-20261117-ucrt-ubuntu-22.04-x86_64}
[ -x "$MINGW/bin/i686-w64-mingw32-clang" ] || { echo "fixtures/device-lost: no llvm-mingw at MINGW=$MINGW (tools/setup-toolchain.sh mingw)" >&2; exit 3; }
# (an exe is linked again only when its source is newer, so the lifted apps stay current)
old() { [ ! -f "$out/$1.exe" ] || [ "$here/$1.c" -nt "$out/$1.exe" ] || [ "$here/build.sh" -nt "$out/$1.exe" ]; }
! old d3d11 || "$MINGW/bin/x86_64-w64-mingw32-clang" -O1 -Wall "$here/d3d11.c" -o "$out/d3d11.exe" -ld3d11 -ldxgi -ldxguid -luser32
CC=$MINGW/bin/i686-w64-mingw32-clang
for p in d3d9:-ld3d9 opengl:-lopengl32; do
  ! old ${p%%:*} || "$CC" -O1 -Wall -ffreestanding -fno-stack-protector -fno-builtin -nostdlib -Wl,--entry=_start -Wl,--subsystem,console \
    "$here/${p%%:*}.c" -o "$out/${p%%:*}.exe" ${p#*:} -lgdi32 -luser32 -lkernel32 -lmsvcrt-os "$("$CC" -print-libgcc-file-name)"
done
echo "$out/d3d11.exe $out/d3d9.exe $out/opengl.exe"
