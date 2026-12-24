#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# fixtures/opengl/build.sh [out dir, default out/opengl]: a 32-bit Windows program that draws with OpenGL
# (scene.c and the parts it calls: tests/gfx/opengl.sh). No C runtime of its own: its C functions come from
# msvcrt.dll, as fixtures/crt32's do. Nothing it makes goes into the repository. Environment: MINGW.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd); out=${1:-$here/../../out/opengl}; mkdir -p "$out"
MINGW=${MINGW:-$HOME/tools/llvm-mingw-20261117-ucrt-ubuntu-22.04-x86_64}; CC=$MINGW/bin/i686-w64-mingw32-clang
[ -x "$CC" ] || { echo "fixtures/opengl: no llvm-mingw at MINGW=$MINGW (tools/setup-toolchain.sh mingw)" >&2; exit 3; }
e=$out/openglscene.exe
# (linked again only when a source is newer, so the lifted app stays current)
if [ ! -f "$e" ] || [ -n "$(find "$here" -newer "$e" \( -name '*.[ch]' -o -name build.sh \) -print)" ]; then
  "$CC" -O1 -Wall -ffreestanding -fno-stack-protector -fno-builtin -nostdlib -Wl,--entry=_start -Wl,--subsystem,console \
    "$here"/*.c -o "$e" -lopengl32 -lgdi32 -luser32 -lkernel32 -lmsvcrt-os "$("$CC" -print-libgcc-file-name)"
fi
echo "$e"
