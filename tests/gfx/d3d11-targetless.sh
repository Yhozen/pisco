#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/gfx/d3d11-targetless.sh: draws with neither a render target nor a depth buffer, and draws that read a texture that is
# their target or that a shader writes (docs/spec/shaders.md, "A draw without a target" and "A texture that is read and
# written"), on fixtures/d3d11-targetless: a program of our own (no game file, no shader compiler) that writes buffers and
# textures from pixel shaders and reads them back. fixtures/d3d11-targetless/build.sh builds it, tools/build-app.sh lifts it
# on base/windows-x64.
# node    strict, in Node (the null back end, which draws nothing): the lines without " gpu ", exit 0 (119 where a record
#         is inconsistent), its 28 shaders translated at run time.
# chrome  in headless Chrome (WebGPU): all the lines of fixtures/d3d11-targetless/expected.txt, no WebGPU error, no draw left
#         out but the one whose viewport is larger than WebGPU has, as many passes as the order of the draws needs (SwiftShader
#         runs them in order anyway: that they are cut shows there in the count alone, with GPU=host in what is read back), and
#         the log names each view that reads zeros once; and a second start from the first one's record of pipelines, none failed.
# D3D11TARGETLESS_PARTS=node,chrome chooses the parts (default both). A run where no part ran is a FAIL.
# Environment: MINGW (see build.sh), JOBS (compiles, default 2), CHROME, GPU.
set -uo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd); cd "$root"
if ! command -v timeout > /dev/null; then timeout() { local s=${1%s}; shift; perl -e 'alarm shift; exec @ARGV or exit 127' "$s" "$@"; }; fi
d=out/d3d11-targetless; fail=0; ran=0; want=fixtures/d3d11-targetless/expected.txt
parts=${D3D11TARGETLESS_PARTS:-node,chrome}
has() { case ",$parts," in *",$1,"*) return 0;; esac; return 1; }
for x in ${parts//,/ }; do case $x in node|chrome) ;; *) echo "D3D11TARGETLESS_PARTS: no part $x (node, chrome)"; echo FAIL; exit 1;; esac; done
result() { printf '%-6s %-10s %s%s\n' "$1" "$2" "$3" "${4:+ ($4)}"; [ "$3" = PASS ] || fail=1; }
mkdir -p $d
fixtures/d3d11-targetless/build.sh $d > $d.fixture.log 2>&1 || { tail -5 $d.fixture.log; echo "the fixture did not build ($d.fixture.log)"; echo FAIL; exit 1; }
app=$d/app/app.wasm
if [ ! -f $app ] || [ ! $app -nt $d/targetless.exe ] || [ -n "$(find rt bases/windows-x64 tools/build-app.sh target/release/lifter -newer $app -print 2>/dev/null | head -1)" ]; then
  env JOBS=${JOBS:-2} BASE=windows-x64 tools/build-app.sh $d/targetless.exe $d/app > $d/build.log 2>&1 || { tail -5 $d/build.log; echo "targetless.exe did not lift or compile ($d/build.log)"; echo FAIL; exit 1; }
fi
lines() { grep '^targetless: ' "$1" | tr -d '\r'; }
if has node; then
  o=$d/node.txt; SW_STRICT=1 SW_CLOCK=16667 timeout 120 node web/run-node.mjs $app $d/targetless.exe > $o 2>&1; rc=$?
  t=$(grep -c 'translated at run time' $o)
  if [ $rc != 0 ]; then result node targetless FAIL "exit $rc: $o"
  elif ! cmp -s <(lines $o | grep -v ' gpu ') <(grep -v ' gpu ' $want); then result node targetless FAIL "prints otherwise than $want: $o"; diff <(lines $o | grep -v ' gpu ') <(grep -v ' gpu ' $want) | head -4
  elif [ "$t" != 28 ] || grep -q 'no translation' $o; then result node targetless FAIL "$t of its 28 shaders translated at run time: $o"
  else result node targetless PASS "$t shaders translated, all records consistent"; fi
  ran=1
fi
if has chrome; then
  chrome=${CHROME:-}; [ -n "$chrome" ] || { [ "$(uname)" = Darwin ] && chrome="/Applications/Google Chrome.app/Contents/MacOS/Google Chrome" || chrome=google-chrome; }
  if [ ! -x "$chrome" ] && ! command -v "$chrome" > /dev/null; then echo "chrome: skipped (no $chrome)"
  else
    rm -rf "$d/profile"
    for n in 1 2; do
      o=$d/chrome$n.txt; CHROME="$chrome" CHROME_PROFILE=$d/profile PORT=${PORT:-8677} PIPELINES=$d/pipelines$n.txt SW_STRICT=1 SW_CLOCK=16667 TIMEOUT=240 timeout 300 node tools/run-chrome.mjs $app $d/targetless.exe > $o 2>&1; rc=$?
      bad=$(grep -e '^gpu: WebGPU error' -e 'no translation' -e '^gpu: pipeline ' -e '^page exception' $o | head -1 | cut -c1-200)
      said=$(grep -c '^gpu: shader [0-9a-f]* reads t0 from .*: it reads zeros' $o); alone=$(sed -n 's/^gpu no target: //p' $o)
      if [ $rc != 0 ]; then result chrome "start $n" FAIL "exit $rc: $o"
      elif [ -n "$bad" ]; then result chrome "start $n" FAIL "$bad"
      elif ! cmp -s <(lines $o) $want; then result chrome "start $n" FAIL "prints otherwise than $want: $o"; diff <(lines $o) $want | head -6
      elif [ "$(grep '^gpu skipped' $o)" != 'gpu skipped: {"a viewport larger than WebGPU has":1}' ]; then result chrome "start $n" FAIL "left out is not the one draw over 32000x32000: $(grep -m 1 '^gpu skipped' $o | cut -c1-200)"
      elif [ "$said" != 6 ]; then result chrome "start $n" FAIL "views that read zeros are named $said times, not 6: $o"
      elif [ "$alone" != "110 draws without a render target, in 96 passes" ]; then result chrome "start $n" FAIL "not 110 draws in 96 passes: $alone"
      elif [ $n = 1 ]; then result chrome "start 1" PASS "$alone; what they wrote and what was read as Direct3D's rules give it"
      else
        # (made: by the warm-up; before: a draw asked for one first, which is as good)
        w=$(grep -o 'warm-up: [0-9]* of [0-9]* recorded made.*; foresight' $o); k=$(grep -c '^[0-9]* [0-9]* {' $d/pipelines1.txt); c=$(grep -c '"compute":{' $d/pipelines1.txt)
        made=$(sed -n 's/^warm-up: \([0-9]*\) of.*/\1/p' <<< "$w"); before=$(sed -n 's/.*, \([0-9]*\) drawn with before.*/\1/p' <<< "$w")
        if [ "$c" = 0 ] || [ "$k" = "$c" ] || [ "$((made + before))" != "$k" ] || grep -q failed <<< "$w"; then result chrome "start 2" FAIL "$w, $k in the record: $o"
        else result chrome "start 2" PASS "the first's $k recorded pipelines made, $c of them compute, none failed; the same lines"; fi
      fi
    done
    ran=1
  fi
fi
[ $ran = 1 ] || { echo "no part ran"; fail=1; }
[ $fail = 0 ] && echo PASS || echo FAIL; exit $fail
