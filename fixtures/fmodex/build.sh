#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# fixtures/fmodex/build.sh <out dir> <fmodex.dll>: fmodex.exe, a 32-bit program that drives FMOD Ex through its C
# API, with the user's own fmodex.dll copied beside it (tests/run.sh fmodex). The import library is made from
# fmodex.def, which holds names only. Environment: MINGW (llvm-mingw folder).
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd); out=$1; dll=$2; mkdir -p "$out"
MINGW=${MINGW:-$HOME/tools/llvm-mingw-20261117-ucrt-ubuntu-22.04-x86_64}; CC=$MINGW/bin/i686-w64-mingw32-clang
"$MINGW/bin/llvm-dlltool" -m i386 -k -d "$here/fmodex.def" -l "$out/libfmodex.a"
"$CC" -O1 -Wall "$here/fmodex.c" -o "$out/fmodex.exe" "$out/libfmodex.a" -lwinmm
cp "$dll" "$out/fmodex.dll"
echo "$out/fmodex.exe"
