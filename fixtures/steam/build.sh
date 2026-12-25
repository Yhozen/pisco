#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# fixtures/steam/build.sh [out dir, default out/steam]: steam.exe, a 32-bit Windows program that asks Steam whether it
# may start, as a game does (tests/run.sh steam). The import library is made here from steam_api.def, twenty-three names
# of functions; nothing of Steam's is used. Environment: MINGW (llvm-mingw folder).
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd); out=${1:-$here/../../out/steam}; mkdir -p "$out"
MINGW=${MINGW:-$HOME/tools/llvm-mingw-20261117-ucrt-ubuntu-22.04-x86_64}
"$MINGW/bin/llvm-dlltool" -m i386 -d "$here/steam_api.def" -l "$out/libsteam_api.a"
"$MINGW/bin/i686-w64-mingw32-clang" -O1 -Wall -ffreestanding -fno-stack-protector -fno-builtin -nostdlib -Wl,--entry=_start -Wl,--subsystem,console \
  "$here/steam.c" -o "$out/steam.exe" -L"$out" -lsteam_api -lkernel32 -lmsvcrt-os
echo "$out/steam.exe"
