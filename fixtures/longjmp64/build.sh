#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# fixtures/longjmp64/build.sh [out dir, default out/longjmp64]: longjmp64.exe, a 64-bit Windows program with a setjmp of its own
# (tests/run.sh longjmp64). Environment: MINGW (llvm-mingw folder).
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd); out=${1:-$here/../../out/longjmp64}; mkdir -p "$out"
MINGW=${MINGW:-$HOME/tools/llvm-mingw-20261117-ucrt-ubuntu-22.04-x86_64}
[ -x "$MINGW/bin/x86_64-w64-mingw32-clang" ] || { echo "fixtures/longjmp64: no llvm-mingw at MINGW=$MINGW (tools/setup-toolchain.sh mingw)" >&2; exit 3; }
"$MINGW/bin/x86_64-w64-mingw32-clang" -O1 "$here/longjmp64.c" "$here/parts.S" -o "$out/longjmp64.exe"
echo "$out/longjmp64.exe"
