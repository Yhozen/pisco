#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/gfx/d3d9-pixels.sh: what Direct3D 9's state looks like once it is drawn, on fixtures/d3d9's pixels.c: a program
# of our own (no game files) that draws 297 squares, each with one piece of state (fog of every kind with the fixed
# function and with shaders, texture stages, lights, transforms, blending, the alpha, depth and stencil tests, shader
# instructions from vs_1_1 to ps_3_0, fans, strips, points and lines), and prints a pixel of each. The lines must be
# fixtures/d3d9/expected-pixels.txt, whose colours were worked out from Direct3D 9's documentation (the comments in
# pixels.c), not recorded. Lifted (tools/build-app.sh), then, each said as PASS or FAIL:
# node    strict in Node (the null GPU back end, which draws nothing): exit 0, 297 squares, every record consistent
# chrome  in headless Chrome (WebGPU on SwiftShader), plain and with scale=2: exit 0, no WebGPU error, no draw left out,
#         and those lines
# PIXELS_PARTS=node,chrome chooses the parts (default both). A run without Chrome says so; where no part ran is a FAIL.
# Environment: MINGW (see build.sh), JOBS (compiles, default 2), CHROME.
set -uo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd); cd "$root"
if ! command -v timeout > /dev/null; then timeout() { local s=${1%s}; shift; perl -e 'alarm shift; exec @ARGV or exit 127' "$s" "$@"; }; fi
d=out/d3d9; exe=$d/d3d9pixels.exe; w=$d/pixels/app.wasm; expected=fixtures/d3d9/expected-pixels.txt; fail=0; ran=0
parts=${PIXELS_PARTS:-node,chrome}
for x in ${parts//,/ }; do case $x in node|chrome) ;; *) echo "PIXELS_PARTS: no part $x (node, chrome)"; echo FAIL; exit 1;; esac; done
want() { case ",$parts," in *",$1,"*) return 0;; esac; return 1; }
result() { printf '%-6s %s%s\n' "$1" "$2" "${3:+ ($3)}"; ran=1; [ "$2" = PASS ] || fail=1; }
mkdir -p $d
fixtures/d3d9/build.sh $d > $d.fixture.log 2>&1 || { tail -5 $d.fixture.log; echo "the fixture did not build ($d.fixture.log)"; echo FAIL; exit 1; }
if [ ! -f $w ] || [ ! $w -nt $exe ] || [ -n "$(find rt bases/windows-x86 tools/build-app.sh target/release/lifter target/release/pisco -newer $w -print 2>/dev/null | head -1)" ]; then
  env JOBS=${JOBS:-2} tools/build-app.sh $exe $d/pixels > $d/pixels.build.log 2>&1 || { tail -5 $d/pixels.build.log; echo "d3d9pixels.exe did not lift or compile ($d/pixels.build.log)"; echo FAIL; exit 1; }
fi
lines() { grep '^d3d9pixels: ' "$1" | tr -d '\r'; }
squares() { tr ';' '\n' | sed 's/^d3d9pixels: \([a-z0-9_ ]*\): /\1: /; s/^ *//'; }   # one a line, to name those that differ
if want node; then
  o=$d/pixels.node.txt; SW_STRICT=1 SW_CLOCK=16667 timeout 120 node web/run-node.mjs $w $exe > $o 2>&1; rc=$?
  if [ $rc != 0 ]; then result node FAIL "exit $rc: $o"
  elif [ "$(lines $o | tail -1)" != "$(tail -1 $expected)" ]; then result node FAIL "$(lines $o | tail -1): $o"
  elif ! grep -q '^pisco: gpu (null back end): .* 0 of the records were inconsistent$' $o; then result node FAIL "$(grep '^pisco: gpu' $o | head -2 | tr '\n' ' ')"
  else result node PASS "$(sed -n 's/^pisco: gpu (null back end): \([0-9]* shaders, [0-9]* pipelines\).*/\1/p' $o), every record consistent"; fi
fi
if want chrome; then
  chrome=${CHROME:-}; [ -n "$chrome" ] || { [ "$(uname)" = Darwin ] && chrome="/Applications/Google Chrome.app/Contents/MacOS/Google Chrome" || chrome=google-chrome; }
  if [ ! -x "$chrome" ] && ! command -v "$chrome" > /dev/null; then echo "chrome not run (no $chrome)"
  else
    # plain, and with each target drawn twice as large (docs/rendering.md), where a line is thinner: the two rows of lines are left out
    for scale in 1 2; do
      o=$d/pixels.chrome$scale.txt; without=; page=; [ $scale = 1 ] || { page=scale=2; without='line (list|strip) '; }
      PAGE=$page CHROME="$chrome" SW_STRICT=1 SW_CLOCK=16667 TIMEOUT=100 timeout 120 node tools/run-chrome.mjs $w $exe > $o 2>&1; rc=$?
      these() { squares | grep -vE "${without:-^$}"; }
      refused=$(grep -m1 -e '^gpu: WebGPU error' -e '^gpu: shader ' -e '^gpu: pipeline ' -e '^page exception' $o | cut -c1-200)
      if [ $rc != 0 ]; then result chrome FAIL "$page exit $rc: $o"
      elif [ -n "$refused" ]; then result chrome FAIL "$page WebGPU refused something: $refused: $o"
      elif ! grep -q '^gpu explicit records: .*"skipped":{}}, 1 presents, 0 WebGPU errors$' $o; then result chrome FAIL "$page draws left out, or errors: $(grep '^gpu explicit records' $o | cut -c1-300): $o"
      elif [ $scale = 2 ] && ! grep -q '^gpu picture: scale 2 ' $o; then result chrome FAIL "the back end did not draw larger: $o"
      elif ! cmp -s <(lines $o | these) <(these < $expected); then
        result chrome FAIL "$page $(diff <(lines $o | these) <(these < $expected) | grep -c '^<') squares have another colour (< here, > as worked out): $o"; diff <(lines $o | these) <(these < $expected) | grep '^[<>]' | head -12
      else result chrome PASS "${page:+$page: }$(tail -1 $expected | sed 's/^d3d9pixels: //'), each the colour worked out for it${without:+, but for the 2 of lines}"; fi
    done
  fi
fi
[ $ran = 1 ] || { echo "no part ran"; fail=1; }
[ $fail = 0 ] && echo PASS || echo FAIL; exit $fail
