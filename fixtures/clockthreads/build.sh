#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# fixtures/clockthreads/build.sh [out dir, default out/clockthreads]: clockthreads.exe, a 64-bit Windows program
# whose threads sleep while its main thread presents frames (tests/run.sh clockthreads). Environment: MINGW
# (llvm-mingw folder).
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd); out=${1:-$here/../../out/clockthreads}; mkdir -p "$out"
MINGW=${MINGW:-$HOME/tools/llvm-mingw-20261117-ucrt-ubuntu-22.04-x86_64}
"$MINGW/bin/x86_64-w64-mingw32-clang" -O2 "$here/clockthreads.c" -o "$out/clockthreads.exe" -ld3d11 -ldxgi -luuid
echo "$out/clockthreads.exe"
