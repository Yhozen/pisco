#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# fixtures/memory64/build.sh [out dir, default out/memory64]: memory64.exe, a 64-bit Windows program that uses memory
# past 4 GiB (docs/memory.md; tests/memory64/run.sh). Environment: MINGW (llvm-mingw folder).
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd); out=${1:-$here/../../out/memory64}; mkdir -p "$out"
MINGW=${MINGW:-$HOME/tools/llvm-mingw-20261117-ucrt-ubuntu-22.04-x86_64}
"$MINGW/bin/x86_64-w64-mingw32-clang" -O2 -mcx16 "$here/memory64.c" -o "$out/memory64.exe"
echo "$out/memory64.exe"
