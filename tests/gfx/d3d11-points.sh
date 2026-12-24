#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/gfx/d3d11-points.sh: geometry shaders that make a triangle strip of each point (docs/spec/shaders.md, "A geometry
# shader of points"), on fixtures/d3d11-points: a program of our own (no game file, no shader compiler) that draws 13
# times with 6 geometry shaders, from first points and instances, with culled faces, by a deferred context, and three
# times as PISCO leaves out, and reads back what was drawn. fixtures/d3d11-points/build.sh builds it, tools/build-app.sh
# lifts it on base/windows-x64.
# node    strict, in Node (the null back end, which draws nothing): the lines without " gpu ", exit 0 (119 where a record
#         is inconsistent), the 5 pairs of shaders translated at run time, and the one that is refused named.
# chrome  in headless Chrome (WebGPU): all the lines of fixtures/d3d11-points/expected.txt, no WebGPU error, and the log
#         names, once each, the three draws left out.
# D3D11POINTS_PARTS=node,chrome chooses the parts (default both). A run where no part ran is a FAIL.
# Environment: MINGW (see build.sh), JOBS (compiles, default 2), CHROME, GPU.
set -uo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd); cd "$root"
if ! command -v timeout > /dev/null; then timeout() { local s=${1%s}; shift; perl -e 'alarm shift; exec @ARGV or exit 127' "$s" "$@"; }; fi
d=out/d3d11-points; fail=0; ran=0; want=fixtures/d3d11-points/expected.txt
parts=${D3D11POINTS_PARTS:-node,chrome}
has() { case ",$parts," in *",$1,"*) return 0;; esac; return 1; }
for x in ${parts//,/ }; do case $x in node|chrome) ;; *) echo "D3D11POINTS_PARTS: no part $x (node, chrome)"; echo FAIL; exit 1;; esac; done
result() { printf '%-6s %-10s %s%s\n' "$1" "$2" "$3" "${4:+ ($4)}"; [ "$3" = PASS ] || fail=1; }
mkdir -p $d
fixtures/d3d11-points/build.sh $d > $d.fixture.log 2>&1 || { tail -5 $d.fixture.log; echo "the fixture did not build ($d.fixture.log)"; echo FAIL; exit 1; }
app=$d/app/app.wasm
if [ ! -f $app ] || [ ! $app -nt $d/points.exe ] || [ -n "$(find rt bases/windows-x64 tools/build-app.sh target/release/lifter -newer $app -print 2>/dev/null | head -1)" ]; then
  env JOBS=${JOBS:-2} BASE=windows-x64 tools/build-app.sh $d/points.exe $d/app > $d/build.log 2>&1 || { tail -5 $d/build.log; echo "points.exe did not lift or compile ($d/build.log)"; echo FAIL; exit 1; }
fi
no='^\(pisco: \)*gpu: shader [0-9a-f]*+[0-9a-f]* has no translation.*a geometry shader that makes more than one strip of a point'
lines() { grep '^points: ' "$1" | tr -d '\r'; }
if has node; then
  o=$d/node.txt; SW_STRICT=1 SW_CLOCK=16667 timeout 120 node web/run-node.mjs $app $d/points.exe > $o 2>&1; rc=$?
  t=$(grep -c '^\(pisco: \)*gpu: shader [0-9a-f]*+[0-9a-f]* translated at run time' $o)
  if [ $rc != 0 ]; then result node points FAIL "exit $rc: $o"
  elif ! cmp -s <(lines $o | grep -v ' gpu ') <(grep -v ' gpu ' $want); then result node points FAIL "prints otherwise than $want: $o"; diff <(lines $o | grep -v ' gpu ') <(grep -v ' gpu ' $want) | head -4
  elif [ "$t" != 5 ] || [ "$(grep -c "$no" $o)" != 1 ] || [ "$(grep -c 'no translation' $o)" != 1 ]; then result node points FAIL "$t of its 5 pairs of shaders translated at run time, the sixth named $(grep -c "$no" $o) times: $o"
  else result node points PASS "$t pairs of shaders translated, the sixth refused by name, all records consistent"; fi
  ran=1
fi
if has chrome; then
  chrome=${CHROME:-}; [ -n "$chrome" ] || { [ "$(uname)" = Darwin ] && chrome="/Applications/Google Chrome.app/Contents/MacOS/Google Chrome" || chrome=google-chrome; }
  if [ ! -x "$chrome" ] && ! command -v "$chrome" > /dev/null; then echo "chrome: skipped (no $chrome)"
  else
    o=$d/chrome.txt; CHROME="$chrome" SW_STRICT=1 SW_CLOCK=16667 TIMEOUT=240 timeout 300 node tools/run-chrome.mjs $app $d/points.exe > $o 2>&1; rc=$?
    said="$(grep -c "$no" $o) $(grep -c '^pisco: d3d11: a draw with a geometry shader, indexed or indirect: skipped' $o) $(grep -c '^pisco: d3d11: a draw with a geometry shader and no list of points: skipped' $o)"
    bad=$(grep -e '^gpu: WebGPU error' -e 'no translation' -e '^gpu: pipeline ' -e '^page exception' $o | grep -v "$no" | head -1 | cut -c1-200)
    if [ $rc != 0 ]; then result chrome points FAIL "exit $rc: $o"
    elif [ -n "$bad" ]; then result chrome points FAIL "$bad"
    elif ! cmp -s <(lines $o) $want; then result chrome points FAIL "prints otherwise than $want: $o"; diff <(lines $o) $want | head -6
    elif [ "$said" != '1 1 1' ]; then result chrome points FAIL "the draws left out are named $said times, not once each: $o"
    else result chrome points PASS "$(lines $o | grep ' gpu ' | grep -vc 'left out') draws as Direct3D's, 3 left out and named"; fi
    ran=1
  fi
fi
[ $ran = 1 ] || { echo "no part ran"; fail=1; }
[ $fail = 0 ] && echo PASS || echo FAIL; exit $fail
