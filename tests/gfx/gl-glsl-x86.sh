#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/gfx/gl-glsl-x86.sh [file.vert ... file.frag ...]: the translation of GLSL 1.10 and 1.20 to WGSL
# (rt/windows-x86/gl_glsl.c), built natively. It writes the stages of each program of tests/gfx/gl-glsl-x86.c (every part of
# the language that is translated; one fragment shader once for each alpha test) and every file must pass naga's
# validation; the program's uniforms and attributes must be where the rules put them; shaders that are not translated
# must be refused at the right line. With an app's own shader files, each fragment shader is translated with every
# vertex shader it links with, and validated too. What the stages compute, fixtures/opengl/glsl.c checks
# (tests/gfx/opengl.sh).
set -euo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd); out=$root/out/gl-glsl-x86; rm -rf "$out"; mkdir -p "$out"
command -v naga > /dev/null || { echo "naga is not installed (tools/setup-toolchain.sh naga)"; exit 1; }
# with these, where the compiler has them, memory read before it is written or past its end stops the program
check="-fsanitize=address,undefined -ftrivial-auto-var-init=pattern"
{ echo 'int main(void) { return 0; }' | ${CC:-cc} -x c $check - -o "$out/check" && "$out/check"; } 2> /dev/null || { check=""; unchecked=" (this compiler checks no memory)"; }
# the gcc of Ubuntu 26.04 calls the format of a vsnprintf null here (-Wformat-truncation), and every caller gives a text: that warning is off
${CC:-cc} -std=c11 -O1 $check -Wall -Wextra -Werror -Wno-format-truncation -Wno-unknown-warning-option -I"$root/rt/windows-x86" "$root/tests/gfx/gl-glsl-x86.c" "$root/rt/windows-x86/gl_glsl.c" -o "$out/gl-glsl-x86"
"$out/gl-glsl-x86" "$out" "$@" > "$out/list.txt" 2> "$out/summary.txt" || { grep FAILED "$out/list.txt" | head -8 || true; head -12 "$out/summary.txt"; exit 1; }
bad=0
for f in "$out"/*.wgsl; do
  naga "$f" > "$f.log" 2>&1 || { bad=$((bad + 1)); [ $bad -gt 3 ] || { echo "naga rejects $(basename "$f"):"; head -12 "$f.log"; }; }
done
[ $bad = 0 ] || { echo "$bad stages rejected by naga"; exit 1; }
echo "$(sed 's/, 0 failures//' "$out/summary.txt"): naga accepts every stage${unchecked:-}"
