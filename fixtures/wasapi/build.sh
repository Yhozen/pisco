#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# fixtures/wasapi/build.sh [out dir, default out/wasapi]: wasapi.exe, a 64-bit Windows program that plays two tones
# through WASAPI's shared mode (tests/run.sh wasapi). Environment: MINGW (llvm-mingw folder).
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd); out=${1:-$here/../../out/wasapi}; mkdir -p "$out"
MINGW=${MINGW:-$HOME/tools/llvm-mingw-20261117-ucrt-ubuntu-22.04-x86_64}
"$MINGW/bin/x86_64-w64-mingw32-clang" -O2 "$here/wasapi.c" -o "$out/wasapi.exe" -lole32 -lksuser
echo "$out/wasapi.exe"
