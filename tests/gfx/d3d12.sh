#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/gfx/d3d12.sh: Direct3D 12's front end (rt/gdk/d3d12.c) on six programs of our own, with no game file and no
# shader compiler: fixtures/d3d12/copy.c (buffer copies, two queues, fences) and lists.c (unordered access views
# cleared, command signatures and ExecuteIndirect, targets' array slices) and objects.c (where a texture's parts lie in
# a buffer, a texture's levels, private data, versioned root signatures, the adapter) and patches.c (patches of 3
# points through a hull and a domain shader that change nothing: drawn as triangles) and rows.c (a constant buffer read
# past the size its shader declares), groups.c (indirect dispatches of few groups, then of more than WebGPU has a side, then of few) and sm6.c (shader model 6: dispatches side by side, elements of 16 bits written from a
# pixel shader, a geometry shader that works its triangles out). Lifted on base/windows-x64.
# node    strict, in Node (the null back end: it draws nothing and runs no shader): fixtures/d3d12/expected.txt and
#         expected-lists.txt without the lines that say "gpu", and in the GPU trace the two commands of an
#         ExecuteIndirect 16 bytes apart, the slices each clear names, and a raw view's flag.
# chrome  in headless Chrome (WebGPU): all the lines, no WebGPU error. It alone runs the page's clear of a buffer. sm6.c's shaders
#         are translated before (target/dxil2spv, else it is left out there), but for its pair with a geometry shader, which only a run
#         hands out: that draw is left out, by its name, and its lines are not looked at.
# native  on the native host (docs/native-host.md; left out without its add-on): all the lines, no error of the GPU's. sm6.c's shaders
#         are translated as it runs (a program without translations beside it), and a second run has them from the store.
# D3D12_PARTS=node,chrome,native chooses the parts (default all). A run where no part ran is a FAIL. Wine's words for copy.c
# are checked by tests/gfx/d3d11.sh; lists.c has not run under Wine or Windows: its numbers are what
# Microsoft's documentation says, but for the two refusals, whose codes (0x80070057, 0x887a0001) no page gives. What
# objects.c, patches.c, rows.c, groups.c and sm6.c print is what they printed on Windows 11 (build 26200).
# Environment: MINGW (see fixtures/d3d12/build.sh), JOBS (compiles, default 2), CHROME, GPU.
set -uo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd); cd "$root"
if ! command -v timeout > /dev/null; then timeout() { local s=${1%s}; shift; perl -e 'alarm shift; exec @ARGV or exit 127' "$s" "$@"; }; fi
d=out/d3d12; fail=0; ran=0; parts=${D3D12_PARTS:-node,chrome,native}
has() { case ",$parts," in *",$1,"*) return 0;; esac; return 1; }
for x in ${parts//,/ }; do case $x in node|chrome|native) ;; *) echo "D3D12_PARTS: no part $x (node, chrome, native)"; echo FAIL; exit 1;; esac; done
result() { printf '%-6s %-10s %s%s\n' "$1" "$2" "$3" "${4:+ ($4)}"; [ "$3" = PASS ] || fail=1; }
mkdir -p $d
fixtures/d3d12/build.sh $d > $d.fixture.log 2>&1 || { tail -5 $d.fixture.log; echo "the fixtures did not build ($d.fixture.log)"; echo FAIL; exit 1; }
addon=${PISCO_NATIVE_GPU:-target/native-gpu/pisco-native-gpu-$(node -p 'process.platform + "-" + process.arch').node}; if has native && [ ! -f "$addon" ]; then echo "native: not run (no $addon: tools/build-native-gpu.sh)"; parts=${parts//native/}; fi
for p in copy lists objects patches rows sm6 groups; do
  app=$d/$p/app.wasm; want=fixtures/d3d12/expected.txt; [ $p = copy ] || want=fixtures/d3d12/expected-$p.txt; gpu=; [ $p = copy ] && gpu=--gpu
  if [ ! -f $app ] || [ ! $app -nt $d/$p.exe ] || [ -n "$(find rt bases/windows-x64 tools/build-app.sh target/release/lifter -newer $app -print 2>/dev/null | head -1)" ]; then
    env JOBS=${JOBS:-2} BASE=windows-x64 tools/build-app.sh $d/$p.exe $d/$p > $d/build-$p.log 2>&1 || { tail -5 $d/build-$p.log; echo "$p.exe did not lift or compile ($d/build-$p.log)"; echo FAIL; exit 1; }
  fi
  lines() { grep "^$p: " "$1" | tr -d '\r'; }
  if has node; then
    o=$d/node-$p.txt; t=$d/node-$p.trace; SW_GPU_TRACE=$t SW_STRICT=1 SW_CLOCK=16667 timeout 120 node web/run-node.mjs $app $d/$p.exe > $o 2>&1; rc=$?
    if [ $rc != 0 ]; then result node $p FAIL "exit $rc: $o"
    elif ! cmp -s <(lines $o | grep -v ' gpu ') <(grep -v ' gpu ' $want); then result node $p FAIL "prints otherwise than $want: $o"; diff <(lines $o | grep -v ' gpu ') <(grep -v ' gpu ' $want) | head -4
    elif [ $p = copy ]; then result node $p PASS "64 KiB copied twice, two queues"
    elif [ $p = patches ]; then
      if ! node tests/gfx/flat.mjs > $d/flat.txt 2>&1; then result node $p FAIL "$(head -1 $d/flat.txt)"; else result node $p PASS "$(cut -d' ' -f2- $d/flat.txt) of what can be drawn without tessellation"; fi
    elif [ $p = rows ] || [ $p = sm6 ] || [ $p = groups ]; then result node $p PASS "drawn (what the GPU gives is the page's)"
    elif [ $p = objects ]; then result node $p PASS "$(wc -l < $want | tr -d ' ') lines as on Windows"
    else
      # a dispatch: buffer, offset lo, hi; a clear: kind, resource, format, dimension, mip, mips, first slice, slices, ...
      at=$(awk '$1 == "DISPATCH_INDIRECT" {print $3}' $t | tr '\n' ' '); slices=$(awk '$1 == "CLEAR_DSV" || $1 == "CLEAR_RTV" || ($1 == "CLEAR_UAV" && $5 != 1) {print $8 "+" $9}' $t | tr '\n' ' ')
      raw=$(awk '$1 == "CLEAR_UAV" && $5 == 1 && $4 == 39 {print $9}' $t | tr '\n' ' '); want_slices="0+1 1+1 2+1 0+3 0+3 1+1 2+1 0+3 1+2 1+2 1+2 1+2 0+3 0+3 0+1 0+1 "   # (three depth views, one of all, one without a description, parts of two; three of colour, the last of parts, and two for 20,000 rectangles; two clears of numbers; two textures of levels)
      rects=$(awk '/^ *CLEAR_(DSV|RTV) .* …$/ {print $1}' $t | tr '\n' ' ')   # (the trace has a command's first 12 words, then … for more: the rectangles)
      if [ "$at" != "32 48 " ]; then result node $p FAIL "the dispatches' arguments are at $at, not 32 48: $t"
      elif [ "$slices" != "$want_slices" ]; then result node $p FAIL "the clears are of the slices $slices, not $want_slices: $t"
      elif [ "$rects" != "CLEAR_DSV CLEAR_DSV CLEAR_RTV CLEAR_RTV CLEAR_RTV " ]; then result node $p FAIL "the clears with rectangles are $rects, not two of depth and three of colour: $t"
      elif [ "$raw" != "1 1 " ]; then result node $p FAIL "the raw views' flags are $raw, not 1 1: $t"
      elif grep -q 'no translation' $o; then result node $p FAIL "$(grep 'no translation' $o | head -1)"
      else result node $p PASS "4 views of buffers cleared, 2 dispatches and 16 clears of slices named as asked, 5 of them of parts"; fi
    fi
    ran=1
  fi
  dx6=; if [ $p = sm6 ] || [ $p = groups ]; then rm -rf $d/shaders; if [ -x "${DXIL2SPV:-target/dxil2spv}" ] && node tools/shader-prep.mjs $d/$p.exe --out $d/shaders > $d/shader-prep-$p.log 2>&1; then dx6=1; else dx6=0; fi; fi
  if has chrome && [ "$dx6" = 0 ]; then echo "chrome $p: not run (no target/dxil2spv: tools/setup-toolchain.sh dxil; $d/shader-prep-$p.log)"
  elif has chrome; then
    chrome=${CHROME:-}; [ -n "$chrome" ] || { [ "$(uname)" = Darwin ] && chrome="/Applications/Google Chrome.app/Contents/MacOS/Google Chrome" || chrome=google-chrome; }
    if [ ! -x "$chrome" ] && ! command -v "$chrome" > /dev/null; then echo "chrome: skipped (no $chrome)"
    else
      o=$d/chrome-$p.txt; CHROME="$chrome" SW_STRICT=1 SW_CLOCK=16667 TIMEOUT=240 timeout 300 node tools/run-chrome.mjs $app $d/$p.exe $gpu > $o 2>&1; rc=$?
      if [ $rc != 0 ]; then result chrome $p FAIL "exit $rc: $o"
      elif [ $p = sm6 ]; then
        if grep -q -e '^gpu: WebGPU error' -e '^page exception' $o || ! cmp -s <(lines $o | grep -v ' slice ') <(grep -v ' slice ' $want) || [ "$(grep 'no translation' $o | grep -vc '+')" != 0 ]; then result chrome $p FAIL "an error, a shader without its translation, or other lines than $want: $o"; diff <(lines $o | grep -v ' slice ') <(grep -v ' slice ' $want) | head -4
        else result chrome $p PASS "3 lines from the GPU as expected; the draw with a geometry shader left out"; fi
      elif grep -q -e '^gpu: WebGPU error' -e 'no translation' -e '^gpu skipped' -e '^page exception' $o; then result chrome $p FAIL "$(grep -e '^gpu: WebGPU error' -e 'no translation' -e '^gpu skipped' -e '^page exception' $o | head -1 | cut -c1-200)"
      elif ! cmp -s <(lines $o) $want; then result chrome $p FAIL "prints otherwise than $want: $o"; diff <(lines $o) $want | head -6
      elif [ $p = lists ] && ! grep -q '^gpu queries: .* with bytes of buffers' $o; then result chrome $p FAIL "the page waited in the list for what a read back heap gets, not at the fence: $o"
      else result chrome $p PASS "$(lines $o | grep -c ' gpu ') lines from the GPU as expected"; fi
      ran=1
    fi
  fi
  if has native; then
    o=$d/native-$p.txt; rm -rf $d/no-shaders $d/store; mkdir -p $d/no-shaders
    native() { env SW_CLOCK=16667 SW_STRICT=1 SW_GPU=native SW_SHADERS=$d/no-shaders SW_SHADER_STORE=$d/store timeout 120 node web/run-node.mjs $app $d/$p.exe > $1 2>&1; }
    native $o; rc=$?; again=; if [ $rc = 0 ] && [ $p = sm6 ]; then native $o.again; rc=$?; again=$(grep -c 'translated at run time' $o.again); fi
    if [ $rc != 0 ]; then result native $p FAIL "exit $rc: $o"
    elif grep -q -e 'WebGPU error' -e 'no translation' -e 'not drawn' -e 'panicked' $o; then result native $p FAIL "$(grep -e 'WebGPU error' -e 'no translation' -e 'not drawn' -e 'panicked' $o | head -1 | cut -c1-200)"
    elif ! cmp -s <(lines $o) $want; then result native $p FAIL "prints otherwise than $want: $o"; diff <(lines $o) $want | head -6
    elif [ $p = sm6 ] && { [ "$(grep -c 'translated at run time' $o)" != 7 ] || [ "$again" != 0 ] || ! cmp -s <(lines $o.again) $want; }; then result native $p FAIL "not its 7 shaders translated in the first run and none in the second, or other lines there: $o, $o.again"
    else result native $p PASS "$(lines $o | grep -c ' gpu ') lines from the GPU as expected$([ $p = sm6 ] && echo ', its shaders translated as it ran and kept')"; fi
    ran=1
  fi
done
[ $ran = 1 ] || { echo "no part ran"; fail=1; }
[ $fail = 0 ] && echo PASS || echo FAIL; exit $fail
