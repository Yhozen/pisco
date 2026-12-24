#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/gfx/gl-arb.sh [program file ...]: the translation of ARB vertex and fragment programs to WGSL
# (rt/windows-x86/gl_arb.c), built natively. It writes the stage of each program of tests/gfx/gl-arb.c (every
# instruction and declaration that is translated; a fragment program once for each alpha test, without and with a clip
# plane) and every file must pass naga's validation; texts that are no program must be refused at the right place. With
# an app's own program files (a .vfp or .vp of its data: id Tech 4's glprogs), each of their programs is translated and
# validated too. What each instruction computes, fixtures/opengl/arb.c checks (tests/gfx/opengl.sh).
set -euo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd); out=$root/out/gl-arb; rm -rf "$out"; mkdir -p "$out"
command -v naga > /dev/null || { echo "naga is not installed (tools/setup-toolchain.sh naga)"; exit 1; }
# with these, where the compiler has them, text printed before it is written stops the program (it runs past its array)
check="-fsanitize=address -ftrivial-auto-var-init=pattern"
{ echo 'int main(void) { return 0; }' | ${CC:-cc} -x c $check - -o "$out/check" && "$out/check"; } 2> /dev/null || check=""
${CC:-cc} -std=c11 -O1 $check -Wall -Wextra -Werror -I"$root/rt/windows-x86" "$root/tests/gfx/gl-arb.c" "$root/rt/windows-x86/gl_arb.c" -o "$out/gl-arb"
"$out/gl-arb" "$out" "$@" > "$out/list.txt" 2> "$out/summary.txt" || { grep FAILED "$out/list.txt" | head -5 || true; head -12 "$out/summary.txt"; exit 1; }
bad=0
for f in "$out"/*.wgsl; do
  naga "$f" > "$f.log" 2>&1 || { bad=$((bad + 1)); [ $bad -gt 3 ] || { echo "naga rejects $(basename "$f"):"; head -12 "$f.log"; }; }
done
[ $bad = 0 ] || { echo "$bad stages rejected by naga"; exit 1; }
echo "$(sed 's/, 0 failures//' "$out/summary.txt"): naga accepts every stage"
