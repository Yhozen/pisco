#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# fixtures/bink/build.sh <out dir> <bink2w64.dll>: bink.exe, a 64-bit program that plays a movie through Bink 2, with
# the user's own bink2w64.dll copied beside it (tests/run.sh bink). The import library is made from bink.def, which
# holds names only. Environment: MINGW (llvm-mingw folder).
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd); out=$1; dll=$2; mkdir -p "$out"
MINGW=${MINGW:-$HOME/tools/llvm-mingw-20261117-ucrt-ubuntu-22.04-x86_64}
"$MINGW/bin/llvm-dlltool" -m i386:x86-64 -d "$here/bink.def" -l "$out/libbink2w64.a"
"$MINGW/bin/x86_64-w64-mingw32-clang" -O1 -Wall "$here/bink.c" -o "$out/bink.exe" "$out/libbink2w64.a" -lwinmm
cp "$dll" "$out/bink2w64.dll"
echo "$out/bink.exe"
