#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# fixtures/clockreads/build.sh [out dir, default out/clockreads]: clockreads.exe, a 64-bit Windows program that reads the
# clock millions of times a second (tests/clockreads/run.sh). Environment: MINGW (llvm-mingw folder).
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd); out=${1:-$here/../../out/clockreads}; mkdir -p "$out"
MINGW=${MINGW:-$HOME/tools/llvm-mingw-20261117-ucrt-ubuntu-22.04-x86_64}
"$MINGW/bin/x86_64-w64-mingw32-clang" -O2 "$here/clockreads.c" -o "$out/clockreads.exe"
echo "$out/clockreads.exe"
