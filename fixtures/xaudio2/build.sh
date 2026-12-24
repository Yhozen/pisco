#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# fixtures/xaudio2/build.sh [out dir, default out/xaudio2]: xaudio2.exe, a 64-bit Windows program of our own that plays a
# tone from XAudio2's callbacks (tests/run.sh xaudio2). Environment: MINGW (llvm-mingw folder).
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd); out=${1:-$here/../../out/xaudio2}; mkdir -p "$out"
MINGW=${MINGW:-$HOME/tools/llvm-mingw-20261117-ucrt-ubuntu-22.04-x86_64}
"$MINGW/bin/x86_64-w64-mingw32-clang" -O2 -Wall -Wextra "$here/xaudio2.c" -o "$out/xaudio2.exe" -lxaudio2_9 -lole32
echo "$out/xaudio2.exe"
