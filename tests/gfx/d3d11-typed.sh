#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/gfx/d3d11-typed.sh: Direct3D 11's typed buffers by their views (docs/spec/shaders.md, "Typed buffers"), on
# fixtures/d3d11-typed: a program of our own whose compute shaders it writes itself (no game file, no shader compiler).
# 35 formats are read through a view whose first element is the 3rd, 32 written so, the integer ones also by a shader of the other integers, one added to, and a draw reads two, one in each stage; the buffers are read
# back and compared with what the program works out. A view of twelve-byte elements is read after each of three writes of its
# buffer. 24 small buffers read side by side, typed, raw and structured ones, are parts of one of the back end's. 480 draws of one pipeline state read each a buffer made before it, in four formats. 16 draws have 12 constant
# buffers, so where a view's elements are is part of the pipeline. fixtures/d3d11-typed/build.sh builds it,
# tools/build-app.sh lifts it on base/windows-x64.
# node    strict, in Node (the null back end, which runs no shader): the lines without " gpu ", its 16 shaders translated
#         at run time, exit 0 (119 where a record is inconsistent).
# chrome  in headless Chrome (WebGPU): all the lines of fixtures/d3d11-typed/expected.txt, no WebGPU error, and
#         of the views asked for their formats before draws (a part of a pipeline's key) at most a quarter worked out: those
#         that are not the draw before's (web/gpu/view-formats.js).
# D3D11TYPED_PARTS=node,chrome chooses the parts (default both). A run where no part ran is a FAIL.
# Environment: MINGW (see build.sh), JOBS (compiles, default 2), CHROME, GPU.
set -uo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd); cd "$root"
if ! command -v timeout > /dev/null; then timeout() { local s=${1%s}; shift; perl -e 'alarm shift; exec @ARGV or exit 127' "$s" "$@"; }; fi
d=out/d3d11-typed; fail=0; ran=0; want=fixtures/d3d11-typed/expected.txt
parts=${D3D11TYPED_PARTS:-node,chrome}
has() { case ",$parts," in *",$1,"*) return 0;; esac; return 1; }
for x in ${parts//,/ }; do case $x in node|chrome) ;; *) echo "D3D11TYPED_PARTS: no part $x (node, chrome)"; echo FAIL; exit 1;; esac; done
result() { printf '%-6s %-10s %s%s\n' "$1" "$2" "$3" "${4:+ ($4)}"; [ "$3" = PASS ] || fail=1; }
mkdir -p $d
fixtures/d3d11-typed/build.sh $d > $d.fixture.log 2>&1 || { tail -5 $d.fixture.log; echo "the fixture did not build ($d.fixture.log)"; echo FAIL; exit 1; }
app=$d/app/app.wasm
if [ ! -f $app ] || [ ! $app -nt $d/typed.exe ] || [ -n "$(find rt bases/windows-x64 tools/build-app.sh target/release/lifter -newer $app -print 2>/dev/null | head -1)" ]; then
  env JOBS=${JOBS:-2} BASE=windows-x64 tools/build-app.sh $d/typed.exe $d/app > $d/build.log 2>&1 || { tail -5 $d/build.log; echo "typed.exe did not lift or compile ($d/build.log)"; echo FAIL; exit 1; }
fi
lines() { grep '^typed: ' "$1" | tr -d '\r'; }
if has node; then
  o=$d/node.txt; SW_STRICT=1 SW_CLOCK=16667 timeout 120 node web/run-node.mjs $app $d/typed.exe > $o 2>&1; rc=$?
  t=$(grep -c 'translated at run time' $o)
  if [ $rc != 0 ]; then result node typed FAIL "exit $rc: $o"
  elif ! cmp -s <(lines $o | grep -v ' gpu ') <(grep -v ' gpu ' $want); then result node typed FAIL "prints otherwise than $want: $o"; diff <(lines $o | grep -v ' gpu ') <(grep -v ' gpu ' $want) | head -4
  elif [ "$t" != 16 ] || grep -q 'no translation' $o; then result node typed FAIL "$t of its 16 shaders translated at run time: $o"
  else result node typed PASS "$t shaders translated, all records consistent"; fi
  ran=1
fi
if has chrome; then
  chrome=${CHROME:-}; [ -n "$chrome" ] || { [ "$(uname)" = Darwin ] && chrome="/Applications/Google Chrome.app/Contents/MacOS/Google Chrome" || chrome=google-chrome; }
  if [ ! -x "$chrome" ] && ! command -v "$chrome" > /dev/null; then echo "chrome: skipped (no $chrome)"
  else
    o=$d/chrome.txt; CHROME="$chrome" SW_STRICT=1 SW_CLOCK=16667 TIMEOUT=240 timeout 300 node tools/run-chrome.mjs $app $d/typed.exe > $o 2>&1; rc=$?
    if [ $rc != 0 ]; then result chrome typed FAIL "exit $rc: $o"
    elif grep -q -e '^gpu: WebGPU error' -e 'no translation' -e '^gpu: compute pipeline ' -e '^page exception' $o; then result chrome typed FAIL "$(grep -e '^gpu: WebGPU error' -e 'no translation' -e '^gpu: compute pipeline ' -e '^page exception' $o | head -1 | cut -c1-200)"
    # (the first 17 draws have three pixel shaders, and views that begin at 17 places: three pipelines, and 100 of its dispatches;
    # the six that read a buffer written again take the pipeline R32G32B32_UINT has. Then 480 draws in four formats: four;
    # and 16 views whose places are in the key: 16)
    elif ! grep -q '^gpu pipelines: 123 made (.* 100 compute)' $o; then result chrome typed FAIL "not the 123 pipelines it needs: $(grep -o '^gpu pipelines: [^)]*)' $o)"
    elif ! formats=$(sed -n 's/^gpu view formats: \([0-9]*\) views asked .*, \([0-9]*\) worked out$/\1 \2/p' $o) || ! [ "${formats% *}" -ge 960 ] || ! [ $((4 * ${formats#* })) -le "${formats% *}" ]; then result chrome typed FAIL "not a quarter or less of the views worked out again: $(grep '^gpu view formats' $o)"
    elif ! cmp -s <(lines $o) $want; then result chrome typed FAIL "prints otherwise than $want: $o"; diff <(lines $o) $want | head -6
    else result chrome typed PASS "$(lines $o | grep -c ' read: 16 of 16') formats read and $(lines $o | grep -c ' written: 10 of 10') written by their views, $(lines $o | grep -c -E ' as u?int: (16 of 16|10 of 10)') times by a shader of the other integers"; fi
    ran=1
  fi
fi
[ $ran = 1 ] || { echo "no part ran"; fail=1; }
[ $fail = 0 ] && echo PASS || echo FAIL; exit $fail
