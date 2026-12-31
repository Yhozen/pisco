#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/gfx/d3d11-views.sh: Direct3D 11's textures seen through views (docs/spec/shaders.md), on fixtures/d3d11-views: a
# program of our own that writes its shaders itself (no game file, no shader compiler). A pixel shader writes a texture
# of five formats through an unordered access view; compute shaders store integers into textures of four other formats and
# add to texels at once (and shaders store numbers of another kind than the view's, and draw them into such targets), and read them through nine views of other formats, by loads and a filter; and a stencil; and
# four typeless block-compressed textures are read through their UNORM and their UNORM_SRGB views, and a volume of blocks; and a
# depth buffer's levels and layers are read as floats; and textures of floats are compared as depths after each way there
# is to write them; and two compute shaders read their constants at another place from dispatch to dispatch.
# fixtures/d3d11-views/build.sh builds it, tools/build-app.sh lifts it on base/windows-x64.
# node    strict, in Node (the null back end, which runs no shader): the lines without " gpu ", its 35 shaders translated
#         at run time, exit 0 (119 where a record is inconsistent).
# chrome  in headless Chrome (WebGPU): all the lines of fixtures/d3d11-views/expected.txt, no WebGPU error, and
#         a second start makes the pipelines the first one recorded, none failing. Of the depth buffers only the levels
#         and layers written since are copied, and those only where the shader takes more than the first component, samples
#         them, or reads the draw's own depth: 18. Of the float textures compared
#         as depths each one written: 30. The copies (6) are destroyed with the textures they are of. The two
#         compute shaders with constants have a layout of ours (web/gpu/layouts.js). Dispatches that follow
#         each other share a pass: four with constants and nine that read other shapes. Between the others
#         something is copied, for the next to read or for the CPU. So the 127 are in 116. On a device
#         without texture-formats-tier1 (SwiftShader) R10G10B10A2_UNORM cannot be written: that draw is skipped and said.
#         Nor does it have R16G16_UNORM: that view is not read, and the log names it.
#         SwiftShader reads a block-compressed texture in a compute shader only after a draw has read it, and does not
#         decode it through an sRGB view (seen in plain WebGPU, without this back end). There the texels of those five
#         textures are not compared: the log must not say that a view of theirs is read as another format.
# D3D11VIEWS_PARTS=node,chrome chooses the parts (default both). A run where no part ran is a FAIL.
# Environment: MINGW (see build.sh), JOBS (compiles, default 2), CHROME, GPU.
set -uo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd); cd "$root"
if ! command -v timeout > /dev/null; then timeout() { local s=${1%s}; shift; perl -e 'alarm shift; exec @ARGV or exit 127' "$s" "$@"; }; fi
d=out/d3d11-views; fail=0; ran=0; want=fixtures/d3d11-views/expected.txt
parts=${D3D11VIEWS_PARTS:-node,chrome}
has() { case ",$parts," in *",$1,"*) return 0;; esac; return 1; }
for x in ${parts//,/ }; do case $x in node|chrome) ;; *) echo "D3D11VIEWS_PARTS: no part $x (node, chrome)"; echo FAIL; exit 1;; esac; done
result() { printf '%-6s %-10s %s%s\n' "$1" "$2" "$3" "${4:+ ($4)}"; [ "$3" = PASS ] || fail=1; }
mkdir -p $d
fixtures/d3d11-views/build.sh $d > $d.fixture.log 2>&1 || { tail -5 $d.fixture.log; echo "the fixture did not build ($d.fixture.log)"; echo FAIL; exit 1; }
app=$d/app/app.wasm
if [ ! -f $app ] || [ ! $app -nt $d/views.exe ] || [ -n "$(find rt bases/windows-x64 tools/build-app.sh target/release/lifter -newer $app -print 2>/dev/null | head -1)" ]; then
  env JOBS=${JOBS:-2} BASE=windows-x64 tools/build-app.sh $d/views.exe $d/app > $d/build.log 2>&1 || { tail -5 $d/build.log; echo "views.exe did not lift or compile ($d/build.log)"; echo FAIL; exit 1; }
fi
soft=""   # set where the block-compressed textures' numbers are not compared (SwiftShader)
plain() { if [ -n "$soft" ]; then sed -E 's/(BC[1-7]_TYPELESS|BC1_UNORM volume): .*/\1: not compared/'; else cat; fi; }
lines() { grep '^views: ' "$1" | tr -d '\r' | plain; }
if has node; then
  o=$d/node.txt; SW_STRICT=1 SW_CLOCK=16667 timeout 120 node web/run-node.mjs $app $d/views.exe > $o 2>&1; rc=$?
  t=$(grep -c 'translated at run time' $o)
  if [ $rc != 0 ]; then result node views FAIL "exit $rc: $o"
  elif ! cmp -s <(lines $o | grep -v ' gpu ') <(grep -v ' gpu ' $want); then result node views FAIL "prints otherwise than $want: $o"; diff <(lines $o | grep -v ' gpu ') <(grep -v ' gpu ' $want) | head -4
  elif [ "$t" != 35 ] || grep -q 'no translation' $o; then result node views FAIL "$t of its 35 shaders translated at run time: $o"
  else result node views PASS "$t shaders translated, all records consistent"; fi
  ran=1
fi
if has chrome; then
  chrome=${CHROME:-}; [ -n "$chrome" ] || { [ "$(uname)" = Darwin ] && chrome="/Applications/Google Chrome.app/Contents/MacOS/Google Chrome" || chrome=google-chrome; }
  if [ ! -x "$chrome" ] && ! command -v "$chrome" > /dev/null; then echo "chrome: skipped (no $chrome)"
  else
    # (a page script that counts the copies made and destroyed, by their label)
    count='const copy = (t) => t.label === "depth as float" || t.label === "float as depth", make = GPUDevice.prototype.createTexture, end = GPUTexture.prototype.destroy; let made = 0, gone = 0;
      GPUDevice.prototype.createTexture = function (d) { if (copy(d)) made++; return make.call(this, d); }; GPUTexture.prototype.destroy = function () { if (copy(this)) console.log(`copies of depths: ${made} made, ${++gone} destroyed`); return end.call(this); };'
    o=$d/chrome.txt; CHROME="$chrome" INIT_SCRIPT="$count" SW_STRICT=1 SW_CLOCK=16667 TIMEOUT=240 timeout 300 node tools/run-chrome.mjs $app $d/views.exe > $o 2>&1; rc=$?
    tier1=""; grep -q '^gpu: .* features: .*texture-formats-tier1' $o || { tier1=", one that this device cannot write skipped and said so"; sed 's/\(writes R10G10B10A2_UNORM\): .*/\1: 0 of 64 texels right, 0 pixels drawn/; s/\(read as R16G16_UNORM\): .*/\1: 0 of 64 texels right, 0 filtered, 0 written again/' $want > $d/want.txt; want=$d/want.txt; }
    grep -q '^gpu: google swiftshader' $o && { soft=", the block-compressed ones' texels not compared on SwiftShader"; plain < $want > $d/want-soft.txt; want=$d/want-soft.txt; }
    if [ $rc != 0 ]; then result chrome views FAIL "exit $rc: $o"
    elif grep -q '^gpu: a texture of bc[1-7]-.* has a view of' $o; then result chrome views FAIL "an sRGB view of a block-compressed texture is read as another format: $(grep -m 1 '^gpu: a texture of bc[1-7]-.* has a view of' $o | cut -c1-200)"
    elif grep -q -e '^gpu: WebGPU error' -e 'no translation' -e '^gpu: compute pipeline ' -e '^page exception' $o; then result chrome views FAIL "$(grep -e '^gpu: WebGPU error' -e 'no translation' -e '^gpu: compute pipeline ' -e '^page exception' $o | head -1 | cut -c1-200)"
    elif ! cmp -s <(lines $o) $want; then result chrome views FAIL "prints otherwise than $want: $o"; diff <(lines $o) $want | head -6
    elif [ -n "$tier1" ] && ! grep -q '^gpu skipped: {"a rgb10a2unorm texture written as texture_storage_2d<rgba16float, write>":1}' $o; then result chrome views FAIL "the draw left out is not named: $o"
    elif [ -n "$tier1" ] && ! grep -q '^gpu: a texture of rg16float .* has a view of DXGI format 35 (rg16unorm)' $o; then result chrome views FAIL "the view not read is not named: $o"
    elif [ "$(grep -o 'levels of depth buffers read as floats [0-9]*' $o)" != 'levels of depth buffers read as floats 18' ]; then result chrome views FAIL "not 18 levels and layers of depth buffers copied: $(grep -o 'levels of depth buffers read as floats [0-9]*' $o) $o"
    elif ! grep -q '^gpu constants: 9 pipelines with a layout of their own' $o; then result chrome views FAIL "the two compute shaders with constants and the seven draws that write from their pixel shaders have no layout of ours: $(grep '^gpu constants' $o) ($o)"
    elif ! grep -q 'levels of float textures compared as depths 30 ' $o; then result chrome views FAIL "not 30 levels of float textures copied: $(grep -o 'levels of float textures compared as depths [0-9]*' $o) $o"
    elif [ "$(grep -o 'copies of depths: .*' $o | tail -1)" != 'copies of depths: 6 made, 6 destroyed' ]; then result chrome views FAIL "the copies of depth buffers and float textures are not destroyed with them: $(grep -o 'copies of depths: .*' $o | tail -1) ($o)"
    elif ! awk '/^gpu compute: / { ok = $3 == 127 && $6 <= 116 } END { exit !ok }' $o; then result chrome views FAIL "not 127 dispatches in at most 116 passes: $(grep '^gpu compute' $o) ($o)"
    else result chrome views PASS "$(lines $o | grep -c ': 64 of 64 texels right, 64 pixels drawn$') formats written by a pixel shader$tier1; $(lines $o | grep -c "compute shader's.*64 .*64 .*64 .*64 ") by a compute shader's integers, $(lines $o | grep -c 'atomic.*: 64 of 64') textures added to; $(lines $o | grep -c 'read as.*: 64 of 64') views of other formats read$soft"; fi
    # again with the same profile: the pipelines of the first run's record, each format's shader among them, made ahead
    rm -rf "$d/profile"; for n in 1 2; do CHROME="$chrome" CHROME_PROFILE=$d/profile PORT=${PORT:-8671} SW_STRICT=1 SW_CLOCK=16667 TIMEOUT=240 timeout 300 node tools/run-chrome.mjs $app $d/views.exe > $d/again$n.txt 2>&1; rc=$?; done
    # (made: by the warm-up; before: a draw asked for one first, which is as good)
    w=$(grep -o 'warm-up: [0-9]* of [0-9]* recorded made.*; foresight' $d/again2.txt); n=$(($(grep -c -e '64 pixels' -e "a pixel shader's floats" $want) + 9))   # (and a depth buffer's levels, and its stencil, and two colours into a texture of floats; and five that read or write a depth buffer beside a colour)
    c=$(sed -n 's/^gpu compute: .* passes; \([0-9]*\) pipelines.*/\1/p' $d/again1.txt); n=$((n + ${c:-0}))   # (and the compute pipelines the first run made: they are in its record too)
    made=$(sed -n 's/^warm-up: \([0-9]*\) of.*/\1/p' <<< "$w"); before=$(sed -n 's/.*, \([0-9]*\) drawn with before.*/\1/p' <<< "$w"); of=$(sed -n 's/^warm-up: [0-9]* of \([0-9]*\) .*/\1/p' <<< "$w")
    if [ $rc != 0 ] || ! cmp -s <(lines $d/again2.txt) $want || [ "${c:-0}" = 0 ] || [ "$of" != "$n" ] || [ "$((made + before))" != "$n" ] || grep -q failed <<< "$w"; then result chrome warm-up FAIL "$w: $d/again2.txt"
    else result chrome warm-up PASS "$n recorded pipelines made, $c of them compute, none failed"; fi
    ran=1
  fi
fi
[ $ran = 1 ] || { echo "no part ran"; fail=1; }
[ $fail = 0 ] && echo PASS || echo FAIL; exit $fail
