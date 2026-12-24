#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/gfx/d3d11-alike.sh: a picture drawn where the depth is equal to that of another vertex shader
# (docs/spec/shaders.md, "The same position in two shaders"), on fixtures/d3d11-alike: a program of our own (no game file,
# no shader compiler) whose three vertex shaders work one position out in the same order, with mad or with mul and add.
# Each lays the depth down and each draws where it is equal, and the program counts the pixels.
# fixtures/d3d11-alike/build.sh builds it, tools/build-app.sh lifts it on base/windows-x64.
# node    strict, in Node (the null back end, which draws nothing): the lines without " gpu ", exit 0 (119 where a record
#         is inconsistent), the 4 shaders translated at run time.
# chrome  in headless Chrome (WebGPU): all the lines of fixtures/d3d11-alike/expected.txt, every pixel of every pair, and
#         no WebGPU error. (GPU=host on a Mac is the case it was written for: SwiftShader joins no multiply and add.)
# D3D11ALIKE_PARTS=node,chrome chooses the parts (default both). A run where no part ran is a FAIL.
# Environment: MINGW (see build.sh), JOBS (compiles, default 2), CHROME, GPU.
set -uo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd); cd "$root"
if ! command -v timeout > /dev/null; then timeout() { local s=${1%s}; shift; perl -e 'alarm shift; exec @ARGV or exit 127' "$s" "$@"; }; fi
d=out/d3d11-alike; fail=0; ran=0; want=fixtures/d3d11-alike/expected.txt
parts=${D3D11ALIKE_PARTS:-node,chrome}
has() { case ",$parts," in *",$1,"*) return 0;; esac; return 1; }
for x in ${parts//,/ }; do case $x in node|chrome) ;; *) echo "D3D11ALIKE_PARTS: no part $x (node, chrome)"; echo FAIL; exit 1;; esac; done
result() { printf '%-6s %-10s %s%s\n' "$1" "$2" "$3" "${4:+ ($4)}"; [ "$3" = PASS ] || fail=1; }
mkdir -p $d
fixtures/d3d11-alike/build.sh $d > $d.fixture.log 2>&1 || { tail -5 $d.fixture.log; echo "the fixture did not build ($d.fixture.log)"; echo FAIL; exit 1; }
app=$d/app/app.wasm
if [ ! -f $app ] || [ ! $app -nt $d/alike.exe ] || [ -n "$(find rt bases/windows-x64 tools/build-app.sh target/release/lifter -newer $app -print 2>/dev/null | head -1)" ]; then
  env JOBS=${JOBS:-2} BASE=windows-x64 tools/build-app.sh $d/alike.exe $d/app > $d/build.log 2>&1 || { tail -5 $d/build.log; echo "alike.exe did not lift or compile ($d/build.log)"; echo FAIL; exit 1; }
fi
lines() { grep '^alike: ' "$1" | tr -d '\r'; }
if has node; then
  o=$d/node.txt; SW_STRICT=1 SW_CLOCK=16667 timeout 120 node web/run-node.mjs $app $d/alike.exe > $o 2>&1; rc=$?
  t=$(grep -c '^\(pisco: \)*gpu: shader [0-9a-f]* translated at run time' $o)
  if [ $rc != 0 ]; then result node alike FAIL "exit $rc: $o"
  elif ! cmp -s <(lines $o | grep -v ' gpu ') <(grep -v ' gpu ' $want); then result node alike FAIL "prints otherwise than $want: $o"; diff <(lines $o | grep -v ' gpu ') <(grep -v ' gpu ' $want) | head -4
  elif [ "$t" != 4 ] || grep -q 'no translation' $o; then result node alike FAIL "$t of its 4 shaders translated at run time: $o"
  else result node alike PASS "$t shaders translated, all records consistent"; fi
  ran=1
fi
if has chrome; then
  chrome=${CHROME:-}; [ -n "$chrome" ] || { [ "$(uname)" = Darwin ] && chrome="/Applications/Google Chrome.app/Contents/MacOS/Google Chrome" || chrome=google-chrome; }
  if [ ! -x "$chrome" ] && ! command -v "$chrome" > /dev/null; then echo "chrome: skipped (no $chrome)"
  else
    o=$d/chrome.txt; CHROME="$chrome" SW_STRICT=1 SW_CLOCK=16667 TIMEOUT=240 timeout 300 node tools/run-chrome.mjs $app $d/alike.exe > $o 2>&1; rc=$?
    bad=$(grep -e '^gpu: WebGPU error' -e 'no translation' -e '^gpu: pipeline ' -e '^page exception' $o | head -1 | cut -c1-200)
    if [ $rc != 0 ]; then result chrome alike FAIL "exit $rc: $o"
    elif [ -n "$bad" ]; then result chrome alike FAIL "$bad"
    elif ! cmp -s <(lines $o) $want; then result chrome alike FAIL "prints otherwise than $want: $o"; diff <(lines $o) $want | head -6
    else result chrome alike PASS "$(lines $o | grep -c ' gpu ') pairs of shaders, every pixel at the same depth"; fi
    ran=1
  fi
fi
[ $ran = 1 ] || { echo "no part ran"; fail=1; }
[ $fail = 0 ] && echo PASS || echo FAIL; exit $fail
