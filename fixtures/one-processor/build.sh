#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# fixtures/one-processor/build.sh [out dir, default out/one-processor]: turns.c as a 32-bit Windows program, turns.exe,
# with no C runtime of its own (printf is msvcrt.dll's). Nothing it makes goes into the repository.
# Environment: MINGW (llvm-mingw folder).
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd); out=${1:-$here/../../out/one-processor}; mkdir -p "$out"
MINGW=${MINGW:-$HOME/tools/llvm-mingw-20261117-ucrt-ubuntu-22.04-x86_64}; CC=$MINGW/bin/i686-w64-mingw32-clang
[ -x "$CC" ] || { echo "fixtures/one-processor: no llvm-mingw at MINGW=$MINGW (tools/setup-toolchain.sh mingw)" >&2; exit 3; }
e=$out/turns.exe
if [ ! -f "$e" ] || [ ! "$e" -nt "$here/turns.c" ] || [ ! "$e" -nt "$here/build.sh" ]; then
  "$CC" -O1 -Wall -Wextra -ffreestanding -fno-stack-protector -fno-builtin -nostdlib -Wl,--entry=_start -Wl,--subsystem,console \
    "$here/turns.c" -o "$e" -lkernel32 -luser32 -lmsvcrt-os "$("$CC" -print-libgcc-file-name)"
fi
echo "$e"
