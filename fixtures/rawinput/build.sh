#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# fixtures/rawinput/build.sh [out dir, default out/rawinput]: rawinput.exe and rawinput32.exe, a 64-bit and a
# 32-bit Windows program that prints the raw input and the legacy input messages its window gets (tests/run.sh rawinput). Environment: MINGW (llvm-mingw folder).
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd); out=${1:-$here/../../out/rawinput}; mkdir -p "$out"
MINGW=${MINGW:-$HOME/tools/llvm-mingw-20261117-ucrt-ubuntu-22.04-x86_64}
"$MINGW/bin/x86_64-w64-mingw32-clang" -O2 "$here/rawinput.c" -o "$out/rawinput.exe" -ld3d11 -ldxgi -luuid
"$MINGW/bin/i686-w64-mingw32-clang" -O2 "$here/rawinput.c" -o "$out/rawinput32.exe" -ld3d11 -ldxgi -luuid
echo "$out/rawinput.exe $out/rawinput32.exe"
