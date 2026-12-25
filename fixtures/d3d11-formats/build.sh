#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# fixtures/d3d11-formats/build.sh [out dir, default out/d3d11-formats]: formats.c as a 32-bit Windows program marked
# large-address-aware, formats.exe, and the two files it reads: WINDOWS/system32/formats.txt (a file of the system
# drive, below the folder the program runs from) and formats.big (65 MiB, sparse: text at four places);
# and `listed`, a folder of 5 empty files with names of 200 letters, for formats.exe --list.
# Nothing it makes goes into the repository. Environment: MINGW (llvm-mingw folder).
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd); out=${1:-$here/../../out/d3d11-formats}; mkdir -p "$out/WINDOWS/system32"
MINGW=${MINGW:-$HOME/tools/llvm-mingw-20261117-ucrt-ubuntu-22.04-x86_64}
[ -x "$MINGW/bin/i686-w64-mingw32-clang" ] || { echo "fixtures/d3d11-formats: no llvm-mingw at MINGW=$MINGW (tools/setup-toolchain.sh mingw)" >&2; exit 3; }
e=$out/formats.exe
if [ ! -f "$e" ] || [ ! "$e" -nt "$here/formats.c" ] || [ ! "$e" -nt "$here/../d3d11-many/sm4.h" ] || [ ! "$e" -nt "$here/build.sh" ]; then
  "$MINGW/bin/i686-w64-mingw32-clang" -O2 -Wall -Wextra -Wno-unused-function -Wl,--large-address-aware "$here/formats.c" -o "$e" -ld3d11 -ldxgi -ldxguid -luuid -luser32 -lgdi32
fi
rm -rf "$out/listed"; mkdir "$out/listed"; long=$(printf 'n%.0s' $(seq 199)); for i in 1 2 3 4 5; do : > "$out/listed/$long$i"; done
echo "a file of the system drive" > "$out/WINDOWS/system32/formats.txt"
# 65 MiB, written at four places only: its start, across the end of its first MiB, at 64 MiB + 100, and its last 4 bytes
b=$out/formats.big
if [ ! -f "$b" ] || [ "$(wc -c < "$b" | tr -d ' ')" != 68157440 ]; then
  rm -f "$b"
  put() { printf '%s' "$2" | dd of="$b" bs=1 seek="$1" conv=notrunc 2> /dev/null; }
  put 0 "thestart"; put $(( (1 << 20) - 8 )) "one MiB|and more"; put $(( (64 << 20) + 100 )) "past 64M"; put $(( (65 << 20) - 4 )) "end."
fi
echo "$e"
