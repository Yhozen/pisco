#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tools/dxbc-wgsl/record.sh: fixtures/dxbc/cs_ops.expected again, from Direct3D 11 under Wine (wined3d on the
# machine's OpenGL, in Xvfb): tools/dxbc-wgsl/csrun.c runs the compute shader tests/dxbc.sh compiled
# (out/dxbc/cs_ops.dxbc; run that first). The words of float arithmetic (0 to 19) are marked `~`: compared within
# 2^-10, as Direct3D allows approximations there (sin, log, rsqrt) and GPUs differ.
# Environment: MINGW (llvm-mingw), RECORD_DISPLAY (default :93)
set -euo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd); out=$root/out/dxbc
MINGW=${MINGW:-$HOME/tools/llvm-mingw-20261117-ucrt-ubuntu-22.04-x86_64}
[ -f "$out/cs_ops.dxbc" ] || { echo "no $out/cs_ops.dxbc: run tests/run.sh dxbc first"; exit 1; }
"$MINGW/bin/x86_64-w64-mingw32-clang" -O1 -Wall -Werror -o "$out/csrun.exe" "$root/tools/dxbc-wgsl/csrun.c" -ld3d11
export DISPLAY=${RECORD_DISPLAY:-:93}
Xvfb "$DISPLAY" -screen 0 640x480x24 > /dev/null 2>&1 & xvfb=$!; trap 'kill $xvfb' EXIT; sleep 2
. "$root/tools/oracle-wine/env.sh"; export WINEPREFIX=$ORACLE_HOME/prefix-tools XDG_RUNTIME_DIR=${XDG_RUNTIME_DIR:-/tmp}
[ -d "$WINEPREFIX" ] || { wineboot -i > /dev/null 2>&1; wineserver -w; }
wine "$out/csrun.exe" "Z:$out/cs_ops.dxbc" 2> "$out/csrun.log" > "$out/csrun.txt"
awk 'NR <= 20 { print $0 " ~"; next } { print }' "$out/csrun.txt" > "$root/fixtures/dxbc/cs_ops.expected"
echo "fixtures/dxbc/cs_ops.expected: $(wc -l < "$out/csrun.txt") words from Direct3D 11 under Wine $WINE_VERSION"
