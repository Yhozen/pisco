#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# fixtures/xaudio27/build.sh [out dir, default out/xaudio27]: xaudio27.exe, a 32-bit Windows program that drives XAudio2
# 2.7 (tests/run.sh xaudio27). Environment: MINGW (llvm-mingw folder).
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd); out=${1:-$here/../../out/xaudio27}; mkdir -p "$out"
MINGW=${MINGW:-$HOME/tools/llvm-mingw-20261117-ucrt-ubuntu-22.04-x86_64}
"$MINGW/bin/i686-w64-mingw32-clang" -O1 -Wall "$here/xaudio27.c" -o "$out/xaudio27.exe" -lole32
echo "$out/xaudio27.exe"
