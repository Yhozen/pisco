#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/gfx/d3d11-early.sh: pixel shaders with [earlydepthstencil] (docs/spec/shaders.md, "The tests before the
# shader"), on fixtures/d3d11-early: a program of our own that writes its shaders itself and counts, in a buffer, the
# pixels of a square half behind a wall, with and without the attribute. Lifted on base/windows-x64 and windows-x86.
# node    strict, in Node (the null back end, which runs no shader): exit 0, all records consistent.
# chrome  in headless Chrome (WebGPU): the lines of fixtures/d3d11-early/expected.txt, no WebGPU error.
# D3D11EARLY_PARTS=node,chrome chooses the parts (default both). A run where no part ran is a FAIL.
# Environment: MINGW (see build.sh), JOBS (compiles, default 2), CHROME, GPU.
set -uo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd); cd "$root"
if ! command -v timeout > /dev/null; then timeout() { local s=${1%s}; shift; perl -e 'alarm shift; exec @ARGV or exit 127' "$s" "$@"; }; fi
d=out/d3d11-early; fail=0; ran=0; want=fixtures/d3d11-early/expected.txt
parts=${D3D11EARLY_PARTS:-node,chrome}
has() { case ",$parts," in *",$1,"*) return 0;; esac; return 1; }
for x in ${parts//,/ }; do case $x in node|chrome) ;; *) echo "D3D11EARLY_PARTS: no part $x (node, chrome)"; echo FAIL; exit 1;; esac; done
result() { printf '%-6s %-10s %s%s\n' "$1" "$2" "$3" "${4:+ ($4)}"; [ "$3" = PASS ] || fail=1; }
mkdir -p $d
fixtures/d3d11-early/build.sh $d > $d.fixture.log 2>&1 || { tail -5 $d.fixture.log; echo "the fixture did not build ($d.fixture.log)"; echo FAIL; exit 1; }
lines() { grep '^early: ' "$1" | tr -d '\r'; }
for n in 64:windows-x64 32:windows-x86; do
  base=${n#*:}; n=${n%%:*}; app=$d/app$n/app.wasm; exe=$d/early$n.exe
  if [ ! -f $app ] || [ ! $app -nt $exe ] || [ -n "$(find rt bases/$base tools/build-app.sh target/release/lifter -newer $app -print 2>/dev/null | head -1)" ]; then
    env JOBS=${JOBS:-2} BASE=$base tools/build-app.sh $exe $d/app$n > $d/build$n.log 2>&1 || { tail -5 $d/build$n.log; echo "early$n.exe did not lift or compile ($d/build$n.log)"; echo FAIL; exit 1; }
  fi
  if has node; then
    o=$d/node$n.txt; SW_STRICT=1 SW_CLOCK=16667 timeout 120 node web/run-node.mjs $app $exe > $o 2>&1; rc=$?
    if [ $rc != 0 ]; then result node early$n FAIL "exit $rc: $o"
    elif ! grep -q '^early: done' $o || grep -q 'no translation' $o; then result node early$n FAIL "$o"
    else result node early$n PASS "all records consistent"; fi
    ran=1
  fi
  if has chrome; then
    chrome=${CHROME:-}; [ -n "$chrome" ] || { [ "$(uname)" = Darwin ] && chrome="/Applications/Google Chrome.app/Contents/MacOS/Google Chrome" || chrome=google-chrome; }
    if [ ! -x "$chrome" ] && ! command -v "$chrome" > /dev/null; then echo "chrome: skipped (no $chrome)"
    else
      o=$d/chrome$n.txt; CHROME="$chrome" SW_STRICT=1 SW_CLOCK=16667 TIMEOUT=240 timeout 300 node tools/run-chrome.mjs $app $exe > $o 2>&1; rc=$?
      if [ $rc != 0 ]; then result chrome early$n FAIL "exit $rc: $o"
      elif grep -q -e '^gpu: WebGPU error' -e 'no translation' -e '^gpu skipped' -e '^page exception' $o; then result chrome early$n FAIL "$(grep -e '^gpu: WebGPU error' -e 'no translation' -e '^gpu skipped' -e '^page exception' $o | head -1 | cut -c1-200)"
      elif ! cmp -s <(lines $o) $want; then result chrome early$n FAIL "prints otherwise than $want: $o"; diff <(lines $o) $want | head -6
      else result chrome early$n PASS "$(lines $o | grep -c counted) cases counted as Direct3D counts"; fi
      ran=1
    fi
  fi
done
[ $ran = 1 ] || { echo "no part ran"; fail=1; }
[ $fail = 0 ] && echo PASS || echo FAIL; exit $fail
