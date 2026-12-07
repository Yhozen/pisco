#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# fixtures/loops/build.sh [out dir, default out/loops]: loops.exe and loops32.exe, the same source as a 64-bit and a
# 32-bit Windows program (llvm-mingw, its C runtime inside each), and loops-native, built for this machine: what it
# prints is what both must print (expected.txt; RECORD=1 writes it again). Environment: MINGW, CC.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd); out=${1:-$here/../../out/loops}; mkdir -p "$out"
MINGW=${MINGW:-$HOME/tools/llvm-mingw-20261117-ucrt-ubuntu-22.04-x86_64}
"$MINGW/bin/x86_64-w64-mingw32-clang" -O2 -mssse3 -static "$here/loops.c" -o "$out/loops.exe"
"$MINGW/bin/i686-w64-mingw32-clang" -O2 -mssse3 -static "$here/loops.c" -o "$out/loops32.exe"
if [ "$(uname -m)" = x86_64 ]; then
  ${CC:-cc} -O2 -mssse3 "$here/loops.c" -o "$out/loops-native"
  # (the 32-bit program's own line is not this machine's to print: it says what it must)
  if [ -n "${RECORD:-}" ]; then "$out/loops-native" | sed -e '/^sum /a x86: backwards copy equal' -e '/^with a call: sum /a x86: backwards copy with a call equal' > "$here/expected.txt"; fi
fi
echo "$out/loops.exe"
