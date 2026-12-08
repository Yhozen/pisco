#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# fixtures/switch/build.sh [out dir, default fixtures/switch]: switch.exe, a 64-bit Windows program with no C runtime
# whose switches are MSVC's forms (switch.S): an index table of bytes or words before the table of offsets from the
# image base, a function in two chunks, a compare on a path decoded late, the sum in the base register; and chunks that
# read the flags of their function's compare (LF4); a loop across chunks (LF5). Environment: MINGW (llvm-mingw folder).
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd); out=${1:-$here}; mkdir -p "$out"
MINGW=${MINGW:-$HOME/tools/llvm-mingw-20261117-ucrt-ubuntu-22.04-x86_64}; CC=$MINGW/bin/x86_64-w64-mingw32-clang
"$CC" -O1 -ffreestanding -fno-stack-protector -fno-builtin -nostdlib -Wl,--entry=start -Wl,--subsystem,console \
  "$here/switch.c" "$here/switch.S" -o "$out/switch.exe" -lkernel32
echo "$out/switch.exe"
