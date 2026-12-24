#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# fixtures/zone/build.sh [out dir, default out/zone]: zone-64.exe and zone-32.exe, one Windows program for both widths that
# tells local time by every function that does (tests/run.sh ucrt). Environment: MINGW.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd); out=${1:-$here/../../out/zone}; mkdir -p "$out"
MINGW=${MINGW:-$HOME/tools/llvm-mingw-20261117-ucrt-ubuntu-22.04-x86_64}
"$MINGW/bin/x86_64-w64-mingw32-clang" -O1 "$here/zone.c" -o "$out/zone-64.exe"
"$MINGW/bin/i686-w64-mingw32-clang" -O1 "$here/zone.c" -o "$out/zone-32.exe"
