#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# fixtures/ucrt/build.sh [out dir, default out/ucrt]: ucrt.exe and start.exe, 64-bit Windows programs (and start32.exe, the
# second one for 32 bits, where a 64-bit number takes two places among the arguments) whose C functions
# come from the Universal C runtime's API sets (llvm-mingw's libucrt), as ezEngine's and Rise of the Tomb Raider's do
# (tests/run.sh ucrt). Environment: MINGW.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd); out=${1:-$here/../../out/ucrt}; mkdir -p "$out"
MINGW=${MINGW:-$HOME/tools/llvm-mingw-20261117-ucrt-ubuntu-22.04-x86_64}
"$MINGW/bin/x86_64-w64-mingw32-clang" -O1 "$here/ucrt.c" -o "$out/ucrt.exe"
"$MINGW/bin/x86_64-w64-mingw32-clang" -O1 "$here/start.c" -o "$out/start.exe"
"$MINGW/bin/i686-w64-mingw32-clang" -O1 "$here/start.c" -o "$out/start32.exe"
# text.exe and text32.exe: text-mode streams; what they print under Wine is expected-text.txt
# (tools/oracle-wine/oracle.sh run fixtures out/ucrt/text.exe | tr -d '\r')
"$MINGW/bin/x86_64-w64-mingw32-clang" -O1 "$here/text.c" -o "$out/text.exe"
"$MINGW/bin/i686-w64-mingw32-clang" -O1 "$here/text.c" -o "$out/text32.exe"
echo "$out/ucrt.exe"
