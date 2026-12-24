#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# fixtures/file-waits/build.sh <out dir>: file-waits.exe there, a 64-bit Windows program whose threads use files while a
# read waits (tests/file-waits.sh makes the files it reads). Environment: MINGW (llvm-mingw folder).
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd); out=$1; mkdir -p "$out"
MINGW=${MINGW:-$HOME/tools/llvm-mingw-20261117-ucrt-ubuntu-22.04-x86_64}
"$MINGW/bin/x86_64-w64-mingw32-clang" -O2 "$here/file-waits.c" -o "$out/file-waits.exe" -lntdll
echo "$out/file-waits.exe"
