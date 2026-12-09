#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# fixtures/perf32/build.sh [out dir, default out/perf32]: perf32.exe, a 32-bit Windows program with no C runtime and
# no SSE (x87 only, as Visual C++ 7.1 compiled the games), built as fixtures/x87 is. Environment: MINGW (llvm-mingw).
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd); out=${1:-$here/../../out/perf32}; mkdir -p "$out"
MINGW=${MINGW:-$HOME/tools/llvm-mingw-20261117-ucrt-ubuntu-22.04-x86_64}; CC=$MINGW/bin/i686-w64-mingw32-clang
"$CC" -O1 -march=i586 -mno-sse -mno-mmx -mfpmath=387 -masm=intel -ffreestanding -fno-stack-protector -fno-builtin \
  -nostdlib -Wl,--entry=_start -Wl,--subsystem,console "$here/perf32.c" -o "$out/perf32.exe" -lkernel32 "$("$CC" -print-libgcc-file-name)"
echo "$out/perf32.exe"
