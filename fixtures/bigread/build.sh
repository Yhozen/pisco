#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# fixtures/bigread/build.sh <out dir>: bigread.exe there, a 64-bit Windows program that reads its app's files back
# (tests/bigapp.sh). Environment: MINGW (llvm-mingw folder).
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd); out=$1; mkdir -p "$out"
MINGW=${MINGW:-$HOME/tools/llvm-mingw-20261117-ucrt-ubuntu-22.04-x86_64}
"$MINGW/bin/x86_64-w64-mingw32-clang" -O2 "$here/bigread.c" -o "$out/bigread.exe"
echo "$out/bigread.exe"
