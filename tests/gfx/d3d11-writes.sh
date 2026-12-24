#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/gfx/d3d11-writes.sh: buffers that a draw's pixel shader writes and the next draw into the same targets reads
# (docs/spec/shaders.md, "A buffer a draw's shader writes"), on fixtures/d3d11-writes: a program of our own (no game file,
# no shader compiler). Written, read, written again and read again, through a view, as vertices, as indices, as an indirect
# draw's arguments, and by a shader tested before it runs; bound to be written and read at once; and nothing bound.
# fixtures/d3d11-writes/build.sh builds it, tools/build-app.sh lifts it on base/windows-x64.
# node    strict, in Node (the null back end, which draws nothing): the lines without " gpu ", its 11 shaders translated at
#         run time, exit 0 (119 where a record is inconsistent).
# chrome  in headless Chrome (WebGPU): all the lines of fixtures/d3d11-writes/expected.txt, no WebGPU error, no draw left
#         out, and the log names, once, the shader whose read view was taken away.
# D3D11WRITES_PARTS=node,chrome chooses the parts (default both). A run where no part ran is a FAIL.
# Environment: MINGW (see build.sh), JOBS (compiles, default 2), CHROME, GPU.
set -uo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd); cd "$root"
if ! command -v timeout > /dev/null; then timeout() { local s=${1%s}; shift; perl -e 'alarm shift; exec @ARGV or exit 127' "$s" "$@"; }; fi
d=out/d3d11-writes; fail=0; ran=0; want=fixtures/d3d11-writes/expected.txt
parts=${D3D11WRITES_PARTS:-node,chrome}
has() { case ",$parts," in *",$1,"*) return 0;; esac; return 1; }
for x in ${parts//,/ }; do case $x in node|chrome) ;; *) echo "D3D11WRITES_PARTS: no part $x (node, chrome)"; echo FAIL; exit 1;; esac; done
result() { printf '%-6s %-10s %s%s\n' "$1" "$2" "$3" "${4:+ ($4)}"; [ "$3" = PASS ] || fail=1; }
mkdir -p $d
fixtures/d3d11-writes/build.sh $d > $d.fixture.log 2>&1 || { tail -5 $d.fixture.log; echo "the fixture did not build ($d.fixture.log)"; echo FAIL; exit 1; }
app=$d/app/app.wasm
if [ ! -f $app ] || [ ! $app -nt $d/writes.exe ] || [ -n "$(find rt bases/windows-x64 tools/build-app.sh target/release/lifter -newer $app -print 2>/dev/null | head -1)" ]; then
  env JOBS=${JOBS:-2} BASE=windows-x64 tools/build-app.sh $d/writes.exe $d/app > $d/build.log 2>&1 || { tail -5 $d/build.log; echo "writes.exe did not lift or compile ($d/build.log)"; echo FAIL; exit 1; }
fi
lines() { grep '^writes: ' "$1" | tr -d '\r'; }
if has node; then
  o=$d/node.txt; SW_STRICT=1 SW_CLOCK=16667 timeout 120 node web/run-node.mjs $app $d/writes.exe > $o 2>&1; rc=$?
  t=$(grep -c 'translated at run time' $o)
  if [ $rc != 0 ]; then result node writes FAIL "exit $rc: $o"
  elif ! cmp -s <(lines $o | grep -v ' gpu ') <(grep -v ' gpu ' $want); then result node writes FAIL "prints otherwise than $want: $o"; diff <(lines $o | grep -v ' gpu ') <(grep -v ' gpu ' $want) | head -4
  elif [ "$t" != 11 ] || grep -q 'no translation' $o; then result node writes FAIL "$t of its 11 shaders translated at run time: $o"
  else result node writes PASS "$t shaders translated, all records consistent"; fi
  ran=1
fi
if has chrome; then
  chrome=${CHROME:-}; [ -n "$chrome" ] || { [ "$(uname)" = Darwin ] && chrome="/Applications/Google Chrome.app/Contents/MacOS/Google Chrome" || chrome=google-chrome; }
  if [ ! -x "$chrome" ] && ! command -v "$chrome" > /dev/null; then echo "chrome: skipped (no $chrome)"
  else
    o=$d/chrome.txt; CHROME="$chrome" SW_STRICT=1 SW_CLOCK=16667 TIMEOUT=240 timeout 300 node tools/run-chrome.mjs $app $d/writes.exe > $o 2>&1; rc=$?
    said=$(grep -c '^gpu: shader [0-9a-f]* reads t0 from the buffer u1 writes: it reads zeros' $o)
    if [ $rc != 0 ]; then result chrome writes FAIL "exit $rc: $o"
    elif grep -q -e '^gpu: WebGPU error' -e 'no translation' -e '^gpu: pipeline ' -e '^page exception' $o; then result chrome writes FAIL "$(grep -e '^gpu: WebGPU error' -e 'no translation' -e '^gpu: pipeline ' -e '^page exception' $o | head -1 | cut -c1-200)"
    elif ! cmp -s <(lines $o) $want; then result chrome writes FAIL "prints otherwise than $want: $o"; diff <(lines $o) $want | head -6
    elif grep -q '^gpu skipped' $o; then result chrome writes FAIL "$(grep -m 1 '^gpu skipped' $o | cut -c1-200)"
    elif [ "$said" != 1 ]; then result chrome writes FAIL "the read view taken away is named $said times, not once: $o"
    else result chrome writes PASS "$(lines $o | grep -c ' gpu ') cases with Direct3D's pixels, no WebGPU error"; fi
    ran=1
  fi
fi
[ $ran = 1 ] || { echo "no part ran"; fail=1; }
[ $fail = 0 ] && echo PASS || echo FAIL; exit $fail
