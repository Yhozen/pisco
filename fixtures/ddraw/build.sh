#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# fixtures/ddraw/build.sh [out dir, default out/ddraw]: ddraw.exe (ddraw.c), a 32-bit Windows program that draws with
# DirectDraw 4 and Direct3D 6 (tests/gfx/ddraw.sh). No C runtime of its own: its C functions come from msvcrt.dll, as
# fixtures/d3d9's do. Nothing it makes goes into the repository.
# Environment: MINGW.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd); out=${1:-$here/../../out/ddraw}; mkdir -p "$out"
MINGW=${MINGW:-$HOME/tools/llvm-mingw-20261117-ucrt-ubuntu-22.04-x86_64}; CC=$MINGW/bin/i686-w64-mingw32-clang
[ -x "$CC" ] || { echo "fixtures/ddraw: no llvm-mingw at MINGW=$MINGW (tools/setup-toolchain.sh mingw)" >&2; exit 3; }
e=$out/ddraw.exe
if [ -f "$e" ] && [ "$e" -nt "$here/ddraw.c" ] && [ "$e" -nt "$here/build.sh" ]; then exit 0; fi
"$CC" -O1 -Wall -ffreestanding -fno-stack-protector -fno-builtin -nostdlib -Wl,--entry=_start -Wl,--subsystem,console \
  "$here/ddraw.c" -o "$e" -lddraw -ldxguid -luser32 -lkernel32 -lmsvcrt-os "$("$CC" -print-libgcc-file-name)"
