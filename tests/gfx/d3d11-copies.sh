#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/gfx/d3d11-copies.sh: copies between textures of two formats (docs/spec/host.md), on fixtures/d3d11-copies: a program
# of our own with no shader and no game file. It copies between block-compressed formats and ones whose texel is as large as
# a block, within typeless families, small levels, slices, volumes, boxes that reach outside or are empty, within one level,
# depths (8 copies of 21 MiB too), 256 tiles in a frame and 20 MiB at once, and reads all of each texture back. fixtures/d3d11-copies/build.sh builds it,
# tools/build-app.sh lifts it on base/windows-x64.
# node    strict, in Node (the null back end, which has no texels): the lines without " gpu ", exit 0 (119 where a record
#         is inconsistent).
# chrome  in headless Chrome (WebGPU): all the lines of fixtures/d3d11-copies/expected.txt, no WebGPU error, the box that reaches
#         outside said once, and the copies through at most 8 buffers, the one over 16 MiB given back once in the 80 frames
#         without such a copy. A device that cannot draw into signed bytes and 16-bit normalized numbers (without
#         texture-formats-tier1: SwiftShader) has such targets in floats: those two copies are left out and named, and the
#         others of their batch are made.
# D3D11COPIES_PARTS=node,chrome chooses the parts (default both). A run where no part ran is a FAIL.
# Environment: MINGW (see build.sh), JOBS (compiles, default 2), CHROME, GPU.
set -uo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd); cd "$root"
if ! command -v timeout > /dev/null; then timeout() { local s=${1%s}; shift; perl -e 'alarm shift; exec @ARGV or exit 127' "$s" "$@"; }; fi
d=out/d3d11-copies; fail=0; ran=0; want=fixtures/d3d11-copies/expected.txt
parts=${D3D11COPIES_PARTS:-node,chrome}
has() { case ",$parts," in *",$1,"*) return 0;; esac; return 1; }
for x in ${parts//,/ }; do case $x in node|chrome) ;; *) echo "D3D11COPIES_PARTS: no part $x (node, chrome)"; echo FAIL; exit 1;; esac; done
result() { printf '%-6s %-10s %s%s\n' "$1" "$2" "$3" "${4:+ ($4)}"; [ "$3" = PASS ] || fail=1; }
mkdir -p $d
fixtures/d3d11-copies/build.sh $d > $d.fixture.log 2>&1 || { tail -5 $d.fixture.log; echo "the fixture did not build ($d.fixture.log)"; echo FAIL; exit 1; }
app=$d/app/app.wasm
if [ ! -f $app ] || [ ! $app -nt $d/copies.exe ] || [ -n "$(find rt bases/windows-x64 tools/build-app.sh target/release/lifter -newer $app -print 2>/dev/null | head -1)" ]; then
  env JOBS=${JOBS:-2} BASE=windows-x64 tools/build-app.sh $d/copies.exe $d/app > $d/build.log 2>&1 || { tail -5 $d/build.log; echo "copies.exe did not lift or compile ($d/build.log)"; echo FAIL; exit 1; }
fi
lines() { grep '^copies: ' "$1" | tr -d '\r'; }
if has node; then
  o=$d/node.txt; SW_STRICT=1 SW_CLOCK=16667 timeout 120 node web/run-node.mjs $app $d/copies.exe > $o 2>&1; rc=$?
  if [ $rc != 0 ]; then result node copies FAIL "exit $rc: $o"
  elif ! cmp -s <(lines $o | grep -v ' gpu ') <(grep -v ' gpu ' $want); then result node copies FAIL "prints otherwise than $want: $o"; diff <(lines $o | grep -v ' gpu ') <(grep -v ' gpu ' $want) | head -4
  elif ! grep -q '; 0 of the records were inconsistent' $o; then result node copies FAIL "the null back end does not say that all records are consistent: $o"
  else result node copies PASS "$(sed -n 's/^copies: \([0-9]*\) asked for/\1/p' $o) copies recorded, all records consistent"; fi
  ran=1
fi
if has chrome; then
  chrome=${CHROME:-}; [ -n "$chrome" ] || { [ "$(uname)" = Darwin ] && chrome="/Applications/Google Chrome.app/Contents/MacOS/Google Chrome" || chrome=google-chrome; }
  if [ ! -x "$chrome" ] && ! command -v "$chrome" > /dev/null; then echo "chrome: skipped (no $chrome)"
  else
    # (a page script that counts the buffers the copies go through, by their label, and the ones over 16 MiB given back)
    count='const make = GPUDevice.prototype.createBuffer; let made = 0; GPUDevice.prototype.createBuffer = function (d) { if (d.label === "between two formats") console.log(`buffers between two formats: ${++made}`); return make.call(this, d); }; const end = GPUBuffer.prototype.destroy; GPUBuffer.prototype.destroy = function () { if (this.label === "between two formats" && this.size > 16777216) console.log("a large buffer given back"); return end.call(this); };'
    o=$d/chrome.txt; CHROME="$chrome" INIT_SCRIPT="$count" SW_STRICT=1 SW_CLOCK=16667 TIMEOUT=240 timeout 300 node tools/run-chrome.mjs $app $d/copies.exe > $o 2>&1; rc=$?
    tier1="" left=""; grep -q '^gpu: .* features: .*texture-formats-tier1' $o || { left='{"a copy from a texture of rgba16float (DXGI format 31) to one of rgba8uint (30)":1,"a copy from a texture of rgba16float (DXGI format 11) to one of rgba16float (10)":1}' tier1=", two that this device has no bits of left out and named"; sed -E 's/(a target of signed bytes into integers|a target of 16-bit normalized numbers into floats): .*/\1: 0 of 64 right/' $want > $d/want.txt; want=$d/want.txt; }
    skipped=$(sed -n 's/^gpu skipped: //p' $o); made=$(sed -n 's/^buffers between two formats: //p' $o | tail -1); n=$(sed -n 's/^gpu copies: .*copies between textures of two formats \([0-9]*\) .*/\1/p' $o)
    if [ $rc != 0 ]; then result chrome copies FAIL "exit $rc: $o"
    elif grep -q -e '^gpu: WebGPU error' -e '^page exception' $o; then result chrome copies FAIL "$(grep -e '^gpu: WebGPU error' -e '^page exception' $o | head -1 | cut -c1-200)"
    elif ! cmp -s <(lines $o) $want; then result chrome copies FAIL "prints otherwise than $want: $o"; diff <(lines $o) $want | head -6
    elif [ "$skipped" != "$left" ]; then result chrome copies FAIL "left out: ${skipped:-nothing} ($o)"
    elif [ "$(grep -c '^gpu: a copy between textures that reaches outside' $o)" != 1 ]; then result chrome copies FAIL "the box that reaches outside is not said once: $o"
    elif [ "${n:-0}" -lt 400 ] || [ "${made:-99}" -gt 8 ]; then result chrome copies FAIL "${n:-0} copies between two formats (at least 400) through ${made:-no} buffers (at most 8): $o"
    elif [ "$(grep -c '^a large buffer given back' $o)" != 1 ]; then result chrome copies FAIL "the buffer over 16 MiB was given back $(grep -c '^a large buffer given back' $o) times, not once: $o"
    else result chrome copies PASS "$(lines $o | grep -c ' gpu ') textures read back, every block as Direct3D's rules give it$tier1; $n copies between two formats through $made buffers"; fi
    ran=1
  fi
fi
[ $ran = 1 ] || { echo "no part ran"; fail=1; }
[ $fail = 0 ] && echo PASS || echo FAIL; exit $fail
