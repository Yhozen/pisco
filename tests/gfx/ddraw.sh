#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/gfx/ddraw.sh: DirectDraw 4 and Direct3D 6 (rt/windows-x86/directdraw.c, direct3d6.c), on fixtures/ddraw's ddraw.c:
# a 32-bit program of our own (no game files), full screen in 16 bits, that prints what it reads back of its surfaces.
# The lines must be fixtures/ddraw/expected.txt, which is what it prints under Wine (tools/oracle-wine). Lifted
# (tools/build-app.sh), then, each said as PASS or FAIL:
# node    strict in Node (the null GPU back end, which draws nothing): exit 0, the lines that need no GPU (display,
#         flipping chain, Blt and colour keys, references), every record consistent
# chrome  in headless Chrome (WebGPU on SwiftShader): exit 0, no WebGPU error, no draw left out, and every line: the
#         pixels Direct3D drew too (depth, edges, blending over pixels written by the CPU, 1555 and 4444 textures, two
#         stages, fog, a scene locked before and after it is flipped)
# DDRAW_PARTS=node,chrome chooses the parts (default both). A run without Chrome says so; where no part ran is a FAIL.
# Environment: MINGW (see fixtures/ddraw/build.sh), JOBS (compiles, default 2), CHROME.
set -uo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd); cd "$root"
if ! command -v timeout > /dev/null; then timeout() { local s=${1%s}; shift; perl -e 'alarm shift; exec @ARGV or exit 127' "$s" "$@"; }; fi
d=out/ddraw; exe=$d/ddraw.exe; w=$d/app/app.wasm; expected=fixtures/ddraw/expected.txt; fail=0; ran=0
parts=${DDRAW_PARTS:-node,chrome}
for x in ${parts//,/ }; do case $x in node|chrome) ;; *) echo "DDRAW_PARTS: no part $x (node, chrome)"; echo FAIL; exit 1;; esac; done
want() { case ",$parts," in *",$1,"*) return 0;; esac; return 1; }
result() { printf '%-6s %s%s\n' "$1" "$2" "${3:+ ($3)}"; ran=1; [ "$2" = PASS ] || fail=1; }
mkdir -p $d
fixtures/ddraw/build.sh $d > $d.fixture.log 2>&1 || { tail -5 $d.fixture.log; echo "the fixture did not build ($d.fixture.log)"; echo FAIL; exit 1; }
if [ ! -f $w ] || [ ! $w -nt $exe ] || [ -n "$(find rt bases/windows-x86 tools/build-app.sh target/release/lifter target/release/pisco -newer $w -print 2>/dev/null | head -1)" ]; then
  env JOBS=${JOBS:-2} tools/build-app.sh $exe $d/app > $d/build.log 2>&1 || { tail -5 $d/build.log; echo "ddraw.exe did not lift or compile ($d/build.log)"; echo FAIL; exit 1; }
fi
lines() { grep '^ddraw: ' "$1" | tr -d '\r'; }
if want node; then
  o=$d/node.txt; SW_STRICT=1 SW_CLOCK=16667 timeout 60 node web/run-node.mjs $w $exe > $o 2>&1; rc=$?
  if [ $rc != 0 ]; then result node FAIL "exit $rc: $o"; tail -3 $o
  elif ! cmp -s <(lines $o | grep -v '^ddraw: gpu:') <(grep -v '^ddraw: gpu:' $expected); then
    result node FAIL "the lines differ (< here, > Wine's): $o"; diff <(lines $o | grep -v '^ddraw: gpu:') <(grep -v '^ddraw: gpu:' $expected) | grep '^[<>]' | head -8
  elif ! grep -q '^pisco: gpu (null back end): .* 0 of the records were inconsistent$' $o; then result node FAIL "$(grep '^pisco: gpu' $o | head -2 | tr '\n' ' ')"
  else result node PASS "$(grep -c '^ddraw: cpu:' $expected) lines as Wine's, every record consistent"; fi
fi
if want chrome; then
  chrome=${CHROME:-}; [ -n "$chrome" ] || { [ "$(uname)" = Darwin ] && chrome="/Applications/Google Chrome.app/Contents/MacOS/Google Chrome" || chrome=google-chrome; }
  if [ ! -x "$chrome" ] && ! command -v "$chrome" > /dev/null; then echo "chrome not run (no $chrome)"
  else
    o=$d/chrome.txt; CHROME="$chrome" SW_STRICT=1 SW_CLOCK=16667 TIMEOUT=80 timeout 100 node tools/run-chrome.mjs $w $exe > $o 2>&1; rc=$?
    refused=$(grep -m1 -e '^gpu: WebGPU error' -e '^gpu: shader ' -e '^gpu: pipeline ' -e '^page exception' $o | cut -c1-200)
    if [ $rc != 0 ]; then result chrome FAIL "exit $rc: $o"
    elif [ -n "$refused" ]; then result chrome FAIL "WebGPU refused something: $refused: $o"
    elif ! grep -q '^gpu explicit records: .*"skipped":{}}, [0-9]* presents, 0 WebGPU errors$' $o; then result chrome FAIL "draws left out, or errors: $(grep '^gpu explicit records' $o | cut -c1-300): $o"
    elif ! cmp -s <(lines $o) $expected; then result chrome FAIL "the lines differ (< here, > Wine's): $o"; diff <(lines $o) $expected | grep '^[<>]' | head -8
    else result chrome PASS "$(grep -c '^ddraw: gpu:' $expected) lines of drawn pixels, and the others, as Wine's"; fi
  fi
fi
[ $ran = 1 ] || { echo "no part ran"; fail=1; }
[ $fail = 0 ] && echo PASS || echo FAIL; exit $fail
