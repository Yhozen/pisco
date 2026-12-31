#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# fixtures/codepages/build.sh [out dir, default out/codepages]: codepages.exe and codepages32.exe, a 64-bit and a 32-bit
# Windows program that turns bytes into UTF-16 and back (tests/run.sh codepages). Environment: MINGW (llvm-mingw folder).
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd); out=${1:-$here/../../out/codepages}; mkdir -p "$out"
MINGW=${MINGW:-$HOME/tools/llvm-mingw-20261117-ucrt-ubuntu-22.04-x86_64}
"$MINGW/bin/x86_64-w64-mingw32-clang" -O2 "$here/codepages.c" -o "$out/codepages.exe"
"$MINGW/bin/i686-w64-mingw32-clang" -O2 "$here/codepages.c" -o "$out/codepages32.exe"
echo "$out/codepages.exe $out/codepages32.exe"
