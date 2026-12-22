#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# fixtures/threads-end/build.sh [out dir, default out/threads-end]: threads-end.exe, a 64-bit Windows program
# that starts and ends 320 threads (tests/threads-end.sh). Environment: MINGW (llvm-mingw folder).
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd); out=${1:-$here/../../out/threads-end}; mkdir -p "$out"
MINGW=${MINGW:-$HOME/tools/llvm-mingw-20261117-ucrt-ubuntu-22.04-x86_64}
"$MINGW/bin/x86_64-w64-mingw32-clang" -O2 "$here/threads-end.c" -o "$out/threads-end.exe"
echo "$out/threads-end.exe"
