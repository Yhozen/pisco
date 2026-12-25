#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# fixtures/below-root/build.sh <out dir>: a game's folder there, whose program lies three folders below it: <out dir>/
# Below/Binaries/Win64/below.exe, Below/Content and Engine/Config beside it (tests/below-root.sh). MINGW: llvm-mingw.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd); out=$1
MINGW=${MINGW:-$HOME/tools/llvm-mingw-20261117-ucrt-ubuntu-22.04-x86_64}
mkdir -p "$out/Below/Binaries/Win64" "$out/Below/Content/Deep" "$out/Engine/Config"
"$MINGW/bin/x86_64-w64-mingw32-clang" -O2 "$here/below.c" -o "$out/Below/Binaries/Win64/below.exe" -lshell32
echo "a file beside the exe" > "$out/Below/Binaries/Win64/beside.txt"
echo "the content's file" > "$out/Below/Content/a.txt"; echo deep > "$out/Below/Content/Deep/b.txt"
echo "the engine's file" > "$out/Engine/Config/base.ini"
awk 'BEGIN { for (i = 0; i < 300000; i++) printf "%09d\n", i * 7919 % 1000003 }' > "$out/Below/Content/big.bin"
echo "$out/Below/Binaries/Win64/below.exe"
