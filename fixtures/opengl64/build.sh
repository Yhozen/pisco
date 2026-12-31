#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# fixtures/opengl64/build.sh [out dir, default out/opengl64]: a 64-bit Windows program that draws with OpenGL 2.1's
# shaders (scene.c: tests/gfx/opengl64.sh). No C runtime of its own: its C functions come from msvcrt.dll, as
# fixtures/crt64's do. Nothing it makes goes into the repository. Environment: MINGW.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd); out=${1:-$here/../../out/opengl64}; mkdir -p "$out"
MINGW=${MINGW:-$HOME/tools/llvm-mingw-20261117-ucrt-ubuntu-22.04-x86_64}; CC=$MINGW/bin/x86_64-w64-mingw32-clang
[ -x "$CC" ] || { echo "fixtures/opengl64: no llvm-mingw at MINGW=$MINGW (tools/setup-toolchain.sh mingw)" >&2; exit 3; }
e=$out/opengl64scene.exe
# (linked again only when a source is newer, so the lifted app stays current)
if [ ! -f "$e" ] || [ -n "$(find "$here" -newer "$e" \( -name '*.[ch]' -o -name build.sh \) -print)" ]; then
  "$CC" -O1 -Wall -ffreestanding -fno-stack-protector -fno-builtin -nostdlib -Wl,--entry=start -Wl,--subsystem,console \
    "$here"/*.c -o "$e" -lopengl32 -lgdi32 -luser32 -lkernel32 -lmsvcrt-os "$("$CC" -print-libgcc-file-name)"
fi
echo "$e"
