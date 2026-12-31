#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/gfx/gl-glsl64.sh [vertex file fragment file]...: the translation of GLSL 1.10 and 1.20 to WGSL
# (rt/windows-x64/gl_glsl.c), built natively. It writes the stages of each program of tests/gfx/gl-glsl64.c (every
# statement, operator, constructor and function that is translated) and every file must pass naga's validation; texts
# outside of what is translated must be refused at the right line. With an app's own shaders, written to files, those too.
# What the stages draw, tests/gfx/opengl64.sh checks.
set -euo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd); out=$root/out/gl-glsl64; rm -rf "$out"; mkdir -p "$out"
command -v naga > /dev/null || { echo "naga is not installed (tools/setup-toolchain.sh naga)"; exit 1; }
# with these, where the compiler has them, a read or a write past an array stops the program
check="-fsanitize=address,undefined -fno-sanitize-recover=undefined"
{ echo 'int main(void) { return 0; }' | ${CC:-cc} -x c $check - -o "$out/check" && "$out/check"; } 2> /dev/null || check=""
${CC:-cc} -std=c11 -O1 $check -Wall -Wextra -Werror -I"$root/rt/windows-x64" "$root/tests/gfx/gl-glsl64.c" "$root/rt/windows-x64/gl_glsl.c" -o "$out/gl-glsl64"
"$out/gl-glsl64" "$out" "$@" > "$out/list.txt" 2> "$out/summary.txt" || { grep FAILED "$out/list.txt" | head -12 || true; head -12 "$out/summary.txt"; exit 1; }
bad=0
for f in "$out"/*.wgsl; do
  naga "$f" > "$f.log" 2>&1 || { bad=$((bad + 1)); [ $bad -gt 3 ] || { echo "naga rejects $(basename "$f"):"; head -12 "$f.log"; }; }
done
[ $bad = 0 ] || { echo "$bad stages rejected by naga"; exit 1; }
echo "$(sed 's/, 0 failures//' "$out/summary.txt"): naga accepts every stage"
