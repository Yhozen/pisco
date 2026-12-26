#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/gfx/d3d11-layers.sh: shaders that choose the layer of the target (docs/spec/shaders.md, "A layer of the target"
# and "A geometry shader that passes a triangle on"), on fixtures/d3d11-layers: a program of our own (no game file, no
# shader compiler) that draws instanced triangles into the slices of volumes, arrays, a cube's level and a depth array,
# from the vertex shader and through geometry shaders, and reads every slice back. fixtures/d3d11-layers/build.sh builds
# it, tools/build-app.sh lifts it on base/windows-x64.
# node    strict, in Node (the null back end, which draws nothing): the lines without " gpu ", exit 0 (119 where a record
#         is inconsistent), its 8 shaders and 4 pairs translated at run time.
# chrome  in headless Chrome (WebGPU): all the lines of fixtures/d3d11-layers/expected.txt, no WebGPU error, draws
#         that follow each other in shared passes; and a second start from the first one's record of pipelines, none failed,
#         with several layers in one pass where draws add to them: 80 times the same draws, each time the same bits.
#         Then `layers.exe bench` twice, one draw a frame into 8 layers: 8 rectangles go into several layers a pass, 600,
#         which could cover the layers many times, into a layer a pass.
#         Then `layers.exe faces` (faces.c), depth alone into the layers of cubes and arrays, 40 frames: a pass a layer
#         first, then over a strip of the layers in one pass. All the lines of expected-faces.txt: every later frame has
#         the first one's depths; and the page's log says of each case what that file says: over a strip, or why not.
#         Again from the first one's record; and without clip distances (the page's without=): the same, no strip.
# D3D11LAYERS_PARTS=node,chrome chooses the parts (default both). A run where no part ran is a FAIL.
# Environment: MINGW (see build.sh), JOBS (compiles, default 2), CHROME, GPU.
set -uo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd); cd "$root"
if ! command -v timeout > /dev/null; then timeout() { local s=${1%s}; shift; perl -e 'alarm shift; exec @ARGV or exit 127' "$s" "$@"; }; fi
d=out/d3d11-layers; fail=0; ran=0; want=fixtures/d3d11-layers/expected.txt
parts=${D3D11LAYERS_PARTS:-node,chrome}
has() { case ",$parts," in *",$1,"*) return 0;; esac; return 1; }
for x in ${parts//,/ }; do case $x in node|chrome) ;; *) echo "D3D11LAYERS_PARTS: no part $x (node, chrome)"; echo FAIL; exit 1;; esac; done
result() { printf '%-6s %-10s %s%s\n' "$1" "$2" "$3" "${4:+ ($4)}"; [ "$3" = PASS ] || fail=1; }
mkdir -p $d
fixtures/d3d11-layers/build.sh $d > $d.fixture.log 2>&1 || { tail -5 $d.fixture.log; echo "the fixture did not build ($d.fixture.log)"; echo FAIL; exit 1; }
app=$d/app/app.wasm
if [ ! -f $app ] || [ ! $app -nt $d/layers.exe ] || [ -n "$(find rt bases/windows-x64 tools/build-app.sh target/release/lifter -newer $app -print 2>/dev/null | head -1)" ]; then
  env JOBS=${JOBS:-2} BASE=windows-x64 tools/build-app.sh $d/layers.exe $d/app > $d/build.log 2>&1 || { tail -5 $d/build.log; echo "layers.exe did not lift or compile ($d/build.log)"; echo FAIL; exit 1; }
fi
# lines of a run of `faces`, its log against what expected-faces.txt says of each case: what is said otherwise, or nothing
faces=fixtures/d3d11-layers/expected-faces.txt
said() { diff <(sed -n 's/^gpu: \(depth alone into .*\)/\1/p' "$1" | tr -d '\r' | sort -u) <(sed -n -e '/nothing said$/d' -e 's/^layers: .*: \(depth alone into .*\)/\1/p' $faces | sort -u) | grep '^[<>]' | head -3; }
lines() { grep '^layers: ' "$1" | tr -d '\r'; }
# (WebGPU says of a query only whether samples passed, and Chrome on a GPU of Apple's gives no more: with GPU=host the count is not compared)
counted() { if [ "${GPU:-}" = host ]; then sed 's/\(samples that passed: \)[1-9][0-9]*$/\1some/'; else cat; fi; }
if has node; then
  o=$d/node.txt; SW_STRICT=1 SW_CLOCK=16667 timeout 120 node web/run-node.mjs $app $d/layers.exe > $o 2>&1; rc=$?
  t="$(grep -c '^\(pisco: \)*gpu: shader [0-9a-f]* translated at run time' $o) $(grep -c '^\(pisco: \)*gpu: shader [0-9a-f]*+[0-9a-f]* translated at run time' $o)"
  if [ $rc != 0 ]; then result node layers FAIL "exit $rc: $o"
  elif ! cmp -s <(lines $o | grep -v ' gpu ') <(grep -v ' gpu ' $want); then result node layers FAIL "prints otherwise than $want: $o"; diff <(lines $o | grep -v ' gpu ') <(grep -v ' gpu ' $want) | head -4
  elif [ "$t" != '8 4' ] || grep -q 'no translation' $o; then result node layers FAIL "shaders and pairs translated: $t, not 8 and 4: $o"
  else result node layers PASS "8 shaders and 4 pairs translated, all records consistent"; fi
  ran=1
fi
if has chrome; then
  chrome=${CHROME:-}; [ -n "$chrome" ] || { [ "$(uname)" = Darwin ] && chrome="/Applications/Google Chrome.app/Contents/MacOS/Google Chrome" || chrome=google-chrome; }
  if [ ! -x "$chrome" ] && ! command -v "$chrome" > /dev/null; then echo "chrome: skipped (no $chrome)"
  else
    rm -rf "$d/profile"
    for n in 1 2; do
      o=$d/chrome$n.txt; CHROME="$chrome" CHROME_PROFILE=$d/profile PORT=${PORT:-8674} PIPELINES=$d/pipelines$n.txt SW_STRICT=1 SW_CLOCK=16667 TIMEOUT=240 timeout 300 node tools/run-chrome.mjs $app $d/layers.exe > $o 2>&1; rc=$?
      bad=$(grep -e '^gpu: WebGPU error' -e 'no translation' -e '^gpu: pipeline ' -e '^page exception' $o | head -1 | cut -c1-200)
      if [ $rc != 0 ]; then result chrome "start $n" FAIL "exit $rc: $o"
      elif [ -n "$bad" ]; then result chrome "start $n" FAIL "$bad"
      elif ! cmp -s <(lines $o | counted) <(counted < $want); then result chrome "start $n" FAIL "prints otherwise than $want: $o"; diff <(lines $o | counted) <(counted < $want) | head -6
      elif ! awk '/^gpu layers: / { ok = $3 == 504 && $12 <= 1683 } END { exit !ok }' $o; then result chrome "start $n" FAIL "not 504 draws in at most 1683 passes (each in its own: more): $(grep '^gpu layers: ' $o)"
      # (the pipelines for several layers a pass are made in the background: the second start has them from the record)
      elif [ $n = 2 ] && ! grep -q '^gpu layers: .*([1-9][0-9]* of several layers each)' $o; then result chrome "start $n" FAIL "no pass of several layers: $(grep '^gpu layers: ' $o)"
      elif [ $n = 1 ]; then result chrome "start 1" PASS "$(sed -n 's/^gpu layers: //p' $o); every slice as Direct3D's rules give it"
      else
        # (made: by the warm-up; before: a draw asked for one first, which is as good)
        w=$(grep -o 'warm-up: [0-9]* of [0-9]* recorded made.*; foresight' $o); k=$(grep -c '"vertex"' $d/pipelines1.txt)
        made=$(sed -n 's/^warm-up: \([0-9]*\) of.*/\1/p' <<< "$w"); before=$(sed -n 's/.*, \([0-9]*\) drawn with before.*/\1/p' <<< "$w")
        if [ "$k" = 0 ] || [ "$((made + before))" != "$k" ] || grep -q failed <<< "$w" || ! grep -q '|l"' $d/pipelines1.txt || ! grep -q '|l=' $d/pipelines1.txt; then result chrome "start 2" FAIL "$w, $k in the record: $o"
        else result chrome "start 2" PASS "the first's $k recorded pipelines made, none failed; the same slices"; fi
      fi
    done
    for each in 8 600; do
      o=$d/bench$each.txt; CHROME="$chrome" CHROME_PROFILE=$d/profile PORT=${PORT:-8674} SW_STRICT=1 TIMEOUT=240 timeout 300 node tools/run-chrome.mjs $app $d/layers.exe bench 8 64 64 1 $each > $o 2>&1; rc=$?
      bad=$(grep -e '^gpu: WebGPU error' -e 'no translation' -e '^gpu: pipeline ' -e '^page exception' $o | head -1 | cut -c1-200); l=$(sed -n 's/^gpu layers: //p' $o)
      if [ $rc != 0 ] || [ -n "$bad" ] || ! grep -q '^layers: bench: ' $o; then result chrome "one draw" FAIL "exit $rc: $o${bad:+: $bad}"
      elif [ $each = 8 ] && ! grep -q '([1-9][0-9]* of several layers each)' <<< "$l"; then result chrome "one draw" FAIL "of 8 rectangles, no pass of several layers: $l"
      elif [ $each = 600 ] && ! grep -q 'in 960 passes$' <<< "$l"; then result chrome "one draw" FAIL "of 600 rectangles, not a layer a pass (120 frames of 8): $l"
      else result chrome "one draw" PASS "of $each rectangles: $l"; fi
    done
    rm -rf "$d/profile"
    for n in 1 2 without; do
      o=$d/faces-$n.txt; page=; [ $n = without ] && page=without=clip-distances
      CHROME="$chrome" CHROME_PROFILE=$d/profile PORT=${PORT:-8674} PAGE=$page PIPELINES=$d/faces-pipelines-$n.txt SW_STRICT=1 SW_CLOCK=16667 TIMEOUT=240 timeout 300 node tools/run-chrome.mjs $app $d/layers.exe faces > $o 2>&1; rc=$?
      bad=$(grep -e '^gpu: WebGPU error' -e 'no translation' -e '^gpu: pipeline ' -e '^gpu: over a strip' -e '^page exception' $o | head -1 | cut -c1-200); l=$(sed -n 's/^gpu layers: //p' $o)
      [ $n = without ] || bad=$bad$(grep -m1 '[1-9][0-9]* failed' $o | cut -c1-200)   # (without: the record's pipelines for a strip are none of this device's)
      if [ $rc != 0 ] || [ -n "$bad" ]; then result chrome "faces $n" FAIL "exit $rc: $o${bad:+: $bad}"
      # (a shader's own clip distances do nothing there: more of those two cases' triangles is drawn)
      elif own=$([ $n = without ] && echo 'gpu .* clip distances:' || echo '^$'); ! cmp -s <(lines $o | grep -v "$own") <(grep -v "$own" $faces); then result chrome "faces $n" FAIL "prints otherwise than $faces: $o"; diff <(lines $o | grep -v "$own") <(grep -v "$own" $faces) | head -6
      elif [ $n = without ]; then
        if grep -q 'over a strip' <<< "$l" || ! grep -q '^gpu: depth alone into .*: the device has no clip-distances' $o; then result chrome "faces $n" FAIL "without clip distances: $l: $o"
        else result chrome "faces $n" PASS "without clip distances a pass a layer, the same depths: $l"; fi
      elif [ -n "$(said $o)" ]; then result chrome "faces $n" FAIL "the log says otherwise than $faces: $o"; said $o
      elif [ $n = 2 ] && { ! grep -q '|t"' $d/faces-pipelines-1.txt || ! grep -q '|t=' $d/faces-pipelines-1.txt || ! grep -q 'warm-up: [1-9][0-9]* of' $o; }; then result chrome "faces $n" FAIL "no pipelines for a strip in the record: $o"
      else result chrome "faces $n" PASS "$l; every depth as in a pass a layer"; fi
    done
    ran=1
  fi
fi
[ $ran = 1 ] || { echo "no part ran"; fail=1; }
[ $fail = 0 ] && echo PASS || echo FAIL; exit $fail
