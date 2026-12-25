#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/gfx/d3d11-layers.sh: shaders that choose the layer of the target (docs/spec/shaders.md, "A layer of the target"
# and "A geometry shader that passes a triangle on"), on fixtures/d3d11-layers: a program of our own (no game file, no
# shader compiler) that draws instanced triangles into the slices of volumes, arrays, a cube's level and a depth array,
# from the vertex shader and through geometry shaders, and reads every slice back. fixtures/d3d11-layers/build.sh builds
# it, tools/build-app.sh lifts it on base/windows-x64.
# node    strict, in Node (the null back end, which draws nothing): the lines without " gpu ", exit 0 (119 where a record
#         is inconsistent), its 8 shaders and 2 pairs translated at run time, and the two pairs refused named with the reason.
# chrome  in headless Chrome (WebGPU): all the lines of fixtures/d3d11-layers/expected.txt, no WebGPU error, the two refused
#         named once each, draws that follow each other in shared passes; and a second start from the first one's record of pipelines, none failed.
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
no='^\(pisco: \)*gpu: shader [0-9a-f]*+[0-9a-f]* has no translation.*a geometry shader of triangles that does more than pass them on: '
lines() { grep '^layers: ' "$1" | tr -d '\r'; }
# (the two geometry shaders that are not drawn, each once, with its reason)
refused() { echo "$(grep -c 'no translation' "$1") $(grep -c "${no}it has an instruction that is no copy" "$1") $(grep -c "${no}SV_Position of a vertex is not that vertex's own" "$1")"; }
if has node; then
  o=$d/node.txt; SW_STRICT=1 SW_CLOCK=16667 timeout 120 node web/run-node.mjs $app $d/layers.exe > $o 2>&1; rc=$?
  t="$(grep -c '^\(pisco: \)*gpu: shader [0-9a-f]* translated at run time' $o) $(grep -c '^\(pisco: \)*gpu: shader [0-9a-f]*+[0-9a-f]* translated at run time' $o)"
  if [ $rc != 0 ]; then result node layers FAIL "exit $rc: $o"
  elif ! cmp -s <(lines $o | grep -v ' gpu ') <(grep -v ' gpu ' $want); then result node layers FAIL "prints otherwise than $want: $o"; diff <(lines $o | grep -v ' gpu ') <(grep -v ' gpu ' $want) | head -4
  elif [ "$t" != '8 2' ] || [ "$(refused $o)" != '2 1 1' ]; then result node layers FAIL "shaders and pairs translated: $t, refused by name: $(refused $o): $o"
  else result node layers PASS "8 shaders and 2 pairs translated, 2 pairs refused by name, all records consistent"; fi
  ran=1
fi
if has chrome; then
  chrome=${CHROME:-}; [ -n "$chrome" ] || { [ "$(uname)" = Darwin ] && chrome="/Applications/Google Chrome.app/Contents/MacOS/Google Chrome" || chrome=google-chrome; }
  if [ ! -x "$chrome" ] && ! command -v "$chrome" > /dev/null; then echo "chrome: skipped (no $chrome)"
  else
    rm -rf "$d/profile"
    for n in 1 2; do
      o=$d/chrome$n.txt; CHROME="$chrome" CHROME_PROFILE=$d/profile PORT=${PORT:-8674} PIPELINES=$d/pipelines$n.txt SW_STRICT=1 SW_CLOCK=16667 TIMEOUT=240 timeout 300 node tools/run-chrome.mjs $app $d/layers.exe > $o 2>&1; rc=$?
      bad=$(grep -e '^gpu: WebGPU error' -e 'no translation' -e '^gpu: pipeline ' -e '^page exception' $o | grep -v "$no" | head -1 | cut -c1-200)
      if [ $rc != 0 ]; then result chrome "start $n" FAIL "exit $rc: $o"
      elif [ -n "$bad" ]; then result chrome "start $n" FAIL "$bad"
      elif ! cmp -s <(lines $o) $want; then result chrome "start $n" FAIL "prints otherwise than $want: $o"; diff <(lines $o) $want | head -6
      elif [ "$(refused $o)" != '2 1 1' ]; then result chrome "start $n" FAIL "the two geometry shaders left out are named $(refused $o) times: $o"
      elif ! awk '/^gpu layers: / { ok = $3 == 22 && $(NF - 1) <= 79 } END { exit !ok }' $o; then result chrome "start $n" FAIL "not 22 draws in at most 79 passes (each in its own: 91): $(grep '^gpu layers: ' $o)"
      elif [ $n = 1 ]; then result chrome "start 1" PASS "$(sed -n 's/^gpu layers: //p' $o); every slice as Direct3D's rules give it"
      else
        # (made: by the warm-up; before: a draw asked for one first, which is as good)
        w=$(grep -o 'warm-up: [0-9]* of [0-9]* recorded made.*; foresight' $o); k=$(grep -c '"vertex"' $d/pipelines1.txt)
        made=$(sed -n 's/^warm-up: \([0-9]*\) of.*/\1/p' <<< "$w"); before=$(sed -n 's/.*, \([0-9]*\) drawn with before.*/\1/p' <<< "$w")
        if [ "$k" = 0 ] || [ "$((made + before))" != "$k" ] || grep -q failed <<< "$w" || ! grep -q '|l' $d/pipelines1.txt; then result chrome "start 2" FAIL "$w, $k in the record: $o"
        else result chrome "start 2" PASS "the first's $k recorded pipelines made, none failed; the same slices"; fi
      fi
    done
    ran=1
  fi
fi
[ $ran = 1 ] || { echo "no part ran"; fail=1; }
[ $fail = 0 ] && echo PASS || echo FAIL; exit $fail
