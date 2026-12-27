#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# fixtures/win32sdl/build.sh [out dir, default out/win32sdl]: win32sdl.exe, a 32-bit Windows program (win32sdl.c), with
# an import library made here for the C runtime's SSE2 maths, which llvm-mingw's has not (ucrt.def).
# Environment: MINGW (llvm-mingw folder).
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd); out=${1:-$here/../../out/win32sdl}; mkdir -p "$out"
MINGW=${MINGW:-$HOME/tools/llvm-mingw-20261117-ucrt-ubuntu-22.04-x86_64}
"$MINGW/bin/llvm-dlltool" -m i386 -d "$here/ucrt.def" -l "$out/libsse2.a"
"$MINGW/bin/i686-w64-mingw32-clang" -O1 -msse2 -Wall -o "$out/win32sdl.exe" "$here/win32sdl.c" -L"$out" -lsse2 -luser32 -lgdi32 -lshell32 -lopengl32 -lwinmm -limm32 -lrpcrt4
echo "$out/win32sdl.exe"
