#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# fixtures/ucrt/build.sh [out dir, default out/ucrt]: ucrt.exe, a 64-bit Windows program whose C functions come from
# the Universal C runtime's API sets (llvm-mingw's libucrt), as ezEngine's do (tests/run.sh ucrt). Environment: MINGW.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd); out=${1:-$here/../../out/ucrt}; mkdir -p "$out"
MINGW=${MINGW:-$HOME/tools/llvm-mingw-20261117-ucrt-ubuntu-22.04-x86_64}
"$MINGW/bin/x86_64-w64-mingw32-clang" -O1 "$here/ucrt.c" -o "$out/ucrt.exe"
echo "$out/ucrt.exe"
