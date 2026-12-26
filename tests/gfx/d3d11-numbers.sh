#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/gfx/d3d11-numbers.sh: the numbers of a vertex and of an instance in Direct3D 11's draws (docs/spec/shaders.md,
# "The number of a vertex and of an instance"), on fixtures/d3d11-numbers: a program of our own (no game file, no shader
# compiler) that draws 26 times: 18 from a first vertex, a base vertex above and below 0 and a first instance, with
# vertex buffers of two strides, of a stride of 0, one that ends before the base vertex and none, and reads back what
# its vertex shaders had; one with elements of another kind of number than the shader's inputs (their bits), one with
# a layout that names an input twice, two into targets of another kind of number than the pixel shader's outputs,
# three whose pixel shader reads inputs that the vertex shader does not give (zeros), and one whose pixel shader reads
# four of 31 outputs, each interpolated in another way. fixtures/d3d11-numbers/build.sh builds it, tools/build-app.sh lifts it on base/windows-x64.
# node    strict, in Node (the null back end, which draws nothing): the lines without " gpu ", its 12 shaders translated at
#         run time, exit 0 (119 where a record is inconsistent).
# chrome  in headless Chrome (WebGPU): all the lines of fixtures/d3d11-numbers/expected.txt, no WebGPU error, and the log
#         names, once each, the two kinds of draw whose numbers are not Direct3D's. Then twice in one browser profile:
#         the second run makes the pipelines of the first one's record before the draws, the three with inputs not
#         given among them (`|i=` in their shaders' names) and the one of 31 outputs (`|m=`), none failed, and prints the same.
# D3D11NUMBERS_PARTS=node,chrome chooses the parts (default both). A run where no part ran is a FAIL.
# Environment: MINGW (see build.sh), JOBS (compiles, default 2), CHROME, GPU.
set -uo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd); cd "$root"
if ! command -v timeout > /dev/null; then timeout() { local s=${1%s}; shift; perl -e 'alarm shift; exec @ARGV or exit 127' "$s" "$@"; }; fi
d=out/d3d11-numbers; fail=0; ran=0; want=fixtures/d3d11-numbers/expected.txt
parts=${D3D11NUMBERS_PARTS:-node,chrome}
has() { case ",$parts," in *",$1,"*) return 0;; esac; return 1; }
for x in ${parts//,/ }; do case $x in node|chrome) ;; *) echo "D3D11NUMBERS_PARTS: no part $x (node, chrome)"; echo FAIL; exit 1;; esac; done
result() { printf '%-6s %-10s %s%s\n' "$1" "$2" "$3" "${4:+ ($4)}"; [ "$3" = PASS ] || fail=1; }
mkdir -p $d
fixtures/d3d11-numbers/build.sh $d > $d.fixture.log 2>&1 || { tail -5 $d.fixture.log; echo "the fixture did not build ($d.fixture.log)"; echo FAIL; exit 1; }
app=$d/app/app.wasm
if [ ! -f $app ] || [ ! $app -nt $d/numbers.exe ] || [ -n "$(find rt bases/windows-x64 tools/build-app.sh target/release/lifter -newer $app -print 2>/dev/null | head -1)" ]; then
  env JOBS=${JOBS:-2} BASE=windows-x64 tools/build-app.sh $d/numbers.exe $d/app > $d/build.log 2>&1 || { tail -5 $d/build.log; echo "numbers.exe did not lift or compile ($d/build.log)"; echo FAIL; exit 1; }
fi
lines() { grep '^numbers: ' "$1" | tr -d '\r'; }
if has node; then
  o=$d/node.txt; SW_STRICT=1 SW_CLOCK=16667 timeout 120 node web/run-node.mjs $app $d/numbers.exe > $o 2>&1; rc=$?
  t=$(grep -c 'translated at run time' $o)
  if [ $rc != 0 ]; then result node numbers FAIL "exit $rc: $o"
  elif ! cmp -s <(lines $o | grep -v ' gpu ') <(grep -v ' gpu ' $want); then result node numbers FAIL "prints otherwise than $want: $o"; diff <(lines $o | grep -v ' gpu ') <(grep -v ' gpu ' $want) | head -4
  elif [ "$t" != 12 ] || grep -q 'no translation' $o; then result node numbers FAIL "$t of its 12 shaders translated at run time: $o"
  else result node numbers PASS "$t shaders translated, all records consistent"; fi
  ran=1
fi
if has chrome; then
  chrome=${CHROME:-}; [ -n "$chrome" ] || { [ "$(uname)" = Darwin ] && chrome="/Applications/Google Chrome.app/Contents/MacOS/Google Chrome" || chrome=google-chrome; }
  if [ ! -x "$chrome" ] && ! command -v "$chrome" > /dev/null; then echo "chrome: skipped (no $chrome)"
  else
    o=$d/chrome.txt; CHROME="$chrome" SW_STRICT=1 SW_CLOCK=16667 TIMEOUT=240 timeout 300 node tools/run-chrome.mjs $app $d/numbers.exe > $o 2>&1; rc=$?
    said="$(grep -c '^gpu: a draw from vertex -2, instance 0, whose shader reads SV_VertexID or SV_InstanceID: vertex buffer 0 cannot start there' $o) $(grep -c '^gpu: an indirect draw whose shader reads SV_VertexID or SV_InstanceID' $o)"
    if [ $rc != 0 ]; then result chrome numbers FAIL "exit $rc: $o"
    elif grep -q -e '^gpu: WebGPU error' -e 'no translation' -e '^gpu: pipeline ' -e '^page exception' $o; then result chrome numbers FAIL "$(grep -e '^gpu: WebGPU error' -e 'no translation' -e '^gpu: pipeline ' -e '^page exception' $o | head -1 | cut -c1-200)"
    elif ! cmp -s <(lines $o) $want; then result chrome numbers FAIL "prints otherwise than $want: $o"; diff <(lines $o) $want | head -6
    elif [ "$said" != '1 1' ]; then result chrome numbers FAIL "the draws whose numbers are not Direct3D's are named $said times, not once each: $o"
    else result chrome numbers PASS "$(lines $o | grep ' gpu ' | grep -vc -e 'not as Direct3D' -e 'names an input twice' -e 'into targets of' -e 'with zeros') draws with Direct3D's numbers and data, 2 without and said so; an input named twice has the first element; $(lines $o | grep -c 'into targets of') with the bits in targets of another kind; $(lines $o | grep -c 'with zeros') whose inputs not given are zeros; one with each input interpolated in its own way"; fi
    rm -rf "$d/profile"; for n in 1 2; do CHROME="$chrome" CHROME_PROFILE=$d/profile PORT=${PORT:-8673} PIPELINES=$d/pipelines$n.txt SW_STRICT=1 SW_CLOCK=16667 TIMEOUT=240 timeout 300 node tools/run-chrome.mjs $app $d/numbers.exe > $d/again$n.txt 2>&1; rc=$?; done
    # (made: by the warm-up; before: a draw asked for one first, which is as good)
    w=$(grep -o 'warm-up: [0-9]* of [0-9]* recorded made.*; foresight' $d/again2.txt); n=$(grep -c '"vertex"' $d/pipelines1.txt); i=$(grep -o '|i=[0-9,]*' $d/pipelines1.txt | sort | tr '\n' ' ')
    made=$(sed -n 's/^warm-up: \([0-9]*\) of.*/\1/p' <<< "$w"); before=$(sed -n 's/.*, \([0-9]*\) drawn with before.*/\1/p' <<< "$w"); of=$(sed -n 's/^warm-up: [0-9]* of \([0-9]*\) .*/\1/p' <<< "$w")
    ways=$(grep -o '|m=[0-9a-z:,-]*' $d/pipelines1.txt | grep -c '^|m=1:l,2:pc,3:f,4:lc,')
    if [ "$i" != '|i=0 |i=1 |i=3,4 ' ]; then result chrome warm-up FAIL "the inputs not given in the record are '$i': $d/pipelines1.txt"
    elif [ "$ways" != 1 ]; then result chrome warm-up FAIL "$ways pipelines in the record with the outputs' ways of 31: $d/pipelines1.txt"
    elif [ $rc != 0 ] || ! cmp -s <(lines $d/again2.txt) $want || [ "$n" = 0 ] || [ "$of" != "$n" ] || [ "$((made + before))" != "$n" ] || grep -q failed <<< "$w"; then result chrome warm-up FAIL "$w, $n in the record: $d/again2.txt"
    else result chrome warm-up PASS "$n recorded pipelines made, none failed; 3 with inputs not given"; fi
    ran=1
  fi
fi
[ $ran = 1 ] || { echo "no part ran"; fail=1; }
[ $fail = 0 ] && echo PASS || echo FAIL; exit $fail
