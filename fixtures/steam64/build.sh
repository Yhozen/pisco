#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# fixtures/steam64/build.sh [out dir, default out/steam64]: steam64.exe, a 64-bit Windows program that asks Steam whether it
# may start, as a game does (tests/run.sh steam64). The import library is made here from steam_api64.def, ten names of
# the functions; nothing of Steam's is used. Environment: MINGW (llvm-mingw folder).
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd); out=${1:-$here/../../out/steam64}; mkdir -p "$out"
MINGW=${MINGW:-$HOME/tools/llvm-mingw-20261117-ucrt-ubuntu-22.04-x86_64}
"$MINGW/bin/llvm-dlltool" -m i386:x86-64 -d "$here/steam_api64.def" -l "$out/libsteam_api64.a"
"$MINGW/bin/x86_64-w64-mingw32-clang" -O1 -Wall -ffreestanding -fno-stack-protector -fno-builtin -nostdlib -Wl,--entry=start -Wl,--subsystem,console \
  "$here/steam64.c" -o "$out/steam64.exe" -L"$out" -lsteam_api64 -lkernel32 -lmsvcrt-os
echo "$out/steam64.exe"
