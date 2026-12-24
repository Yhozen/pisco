#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# fixtures/dsound3d/build.sh [out dir, default out/dsound3d]: dsound3d.exe, a 32-bit Windows program that drives
# DirectSound's 3D buffers and listener (tests/run.sh dsound3d). Environment: MINGW (llvm-mingw folder).
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd); out=${1:-$here/../../out/dsound3d}; mkdir -p "$out"
MINGW=${MINGW:-$HOME/tools/llvm-mingw-20261117-ucrt-ubuntu-22.04-x86_64}
"$MINGW/bin/i686-w64-mingw32-clang" -O1 -Wall "$here/dsound3d.c" -o "$out/dsound3d.exe" -ldsound -lole32 -luser32
echo "$out/dsound3d.exe"
