#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# fixtures/switch32/build.sh [out dir, default out/switch32]: switch32.exe, a 32-bit Windows program with no C runtime and
# no relocations, so that nothing but the code names a switch's cases. Environment: MINGW (llvm-mingw folder).
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd); out=${1:-$here/../../out/switch32}; mkdir -p "$out"
MINGW=${MINGW:-$HOME/tools/llvm-mingw-20261117-ucrt-ubuntu-22.04-x86_64}; CC=$MINGW/bin/i686-w64-mingw32-clang
"$CC" -O1 -ffreestanding -fno-stack-protector -fno-builtin -nostdlib -Wl,--entry=_start -Wl,--subsystem,console \
  -Wl,--disable-dynamicbase,--disable-reloc-section "$here/switch32.c" -o "$out/switch32.exe" -lkernel32
echo "$out/switch32.exe"
