#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/gfx/d3d11-draws.sh: draws of a Direct3D 11 game of 2016 that WebGPU refused as the back end gave them, and
# their neighbours, on fixtures/d3d11-draws: a 32-bit program of our own, run from a folder (no image). It draws
# depth with a target bound and no pixel shader, with pixel shaders that write fewer or more targets than are bound,
# with a write mask of 0, with targets of mixed formats and with five targets of 40 bytes a pixel; clears the depth or the stencil alone before a copy; compares against R32_FLOAT, R16_UNORM and depth textures
# read through float views (point and linear, sample_c and sample_c_lz, and the same textures read without
# comparison); blends into R32_FLOAT, R16_FLOAT, R32G32_FLOAT and R32G32B32A32_FLOAT targets; draws while another
# thread makes buffers and lets go of them; draws patches, which are left out; draws and blends into an
# R11G11B10_FLOAT target, makes its levels, resolves one and clears one through an unordered access view; draws
# with a vertex shader that reads 11 storage buffers, one of them read through a texture, also with no pixel shader
# and a target bound; reads five views of such a buffer (whole rows of the texture and parts of them, at offsets that
# are multiples of 16 bytes and one that is not) after the app and the GPU wrote it; and draws with depth clipping
# off and on. Then it reads its targets back. No game file, no shader compiler:
# fixtures/d3d11-draws/build.sh builds it, tools/build-app.sh lifts it on base/windows-x86. Each part is said as PASS
# or FAIL:
# node    strict in Node (the null GPU back end): exit 0, the lines of fixtures/d3d11-draws/expected.txt without
#         those of the GPU (" gpu "), its 24 shaders translated at run time, no record inconsistent, the 32 draws of
#         patches said and counted.
# chrome  in headless Chrome (WebGPU): all of expected.txt's lines, no WebGPU error, no draw skipped but the 32 of patches and
#         the one without a target, which the log names, 19 copies a frame of buffers read through a texture, the whole rows of
#         those views that begin at a multiple of 16 bytes straight from the buffer (2,228,224 bytes a frame, and
#         262,976 through a padded buffer), no exception in the page.
#         Then again without float32-blendable (the page's without=): the same, but the three 32-bit float
#         targets are written without blending (said once), as the back end does on a device without the feature.
#         With GPU=host the machine's own GPU draws (Metal on a Mac); the lines are the same.
#         Then --leave, two frames and the end of the process: both are shown, and it ends with exit code 0; and in a
#         page without WebGPU, where nothing reads what the app draws, it ends too, after 10 s.
# D3D11DRAWS_PARTS=node,chrome chooses the parts (default both). A run where no part ran is a FAIL.
# Environment: MINGW (see build.sh), JOBS (compiles, default 2), CHROME, GPU.
set -uo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd); cd "$root"
if ! command -v timeout > /dev/null; then timeout() { local s=${1%s}; shift; perl -e 'alarm shift; exec @ARGV or exit 127' "$s" "$@"; }; fi
d=out/d3d11-draws; fail=0; ran=0; want=fixtures/d3d11-draws/expected.txt
parts=${D3D11DRAWS_PARTS:-node,chrome}
has() { case ",$parts," in *",$1,"*) return 0;; esac; return 1; }
for x in ${parts//,/ }; do case $x in node|chrome) ;; *) echo "D3D11DRAWS_PARTS: no part $x (node, chrome)"; echo FAIL; exit 1;; esac; done
result() { printf '%-6s %-10s %s%s\n' "$1" "$2" "$3" "${4:+ ($4)}"; [ "$3" = PASS ] || fail=1; }
mkdir -p $d
fixtures/d3d11-draws/build.sh $d > $d.fixture.log 2>&1 || { tail -5 $d.fixture.log; echo "the fixture did not build ($d.fixture.log)"; echo FAIL; exit 1; }
app=$d/app/app.wasm
if [ ! -f $app ] || [ ! $app -nt $d/draws.exe ] || [ -n "$(find rt bases/windows-x86 tools/build-app.sh target/release/lifter -newer $app -print 2>/dev/null | head -1)" ]; then
  env JOBS=${JOBS:-2} BASE=windows-x86 tools/build-app.sh $d/draws.exe $d/app > $d/build.log 2>&1 || { tail -5 $d/build.log; echo "draws.exe did not lift or compile ($d/build.log)"; echo FAIL; exit 1; }
fi
lines() { grep '^draws: ' "$1" | tr -d '\r'; }

if has node; then
  o=$d/node.txt
  SW_STRICT=1 SW_CLOCK=16667 timeout 300 node web/run-node.mjs $app $d/draws.exe > $o 2>&1; rc=$?
  t=$(grep -c 'translated at run time' $o)
  if [ $rc != 0 ]; then result node draws FAIL "exit $rc: $o"
  elif ! cmp -s <(lines $o | grep -v ' gpu ') <(grep -v ' gpu ' $want); then result node draws FAIL "prints otherwise than $want: $o"; diff <(lines $o | grep -v ' gpu ') <(grep -v ' gpu ' $want) | head -4
  elif [ "$t" != 24 ] || grep -q 'no translation' $o; then result node draws FAIL "$t of its 24 shaders translated at run time: $o"
  elif ! grep -q '^pisco: gpu (null back end): .* 20 presents; 0 of the records were inconsistent$' $o; then result node draws FAIL "$(grep '^pisco: gpu (null' $o | head -1)"
  elif [ "$(grep -c 'd3d11: a draw of patches: skipped' $o)" != 1 ] || ! grep -q '; 32 draws of patches left out' $o; then result node draws FAIL "the draws of patches are not said once and counted as 32: $o"
  else result node draws PASS "24 shaders translated, 20 presents, all records consistent"; fi
  ran=1
fi

if has chrome; then
  chrome=${CHROME:-}; [ -n "$chrome" ] || { [ "$(uname)" = Darwin ] && chrome="/Applications/Google Chrome.app/Contents/MacOS/Google Chrome" || chrome=google-chrome; }
  if [ ! -x "$chrome" ] && ! command -v "$chrome" > /dev/null; then echo "chrome: skipped (no $chrome)"
  else
    # (without float32-blendable the three 32-bit float targets hold what was drawn, not the sum)
    for run in plain without; do
      o=$d/chrome-$run.txt; page=; exp=$want
      if [ $run = without ]; then
        page=without=float32-blendable; exp=$d/expected-without.txt
        sed -e 's/^\(draws: gpu blended: R32_FLOAT:\) .*/\1 0.500/' -e 's/^\(draws: gpu blended: R32G32_FLOAT:\) .*/\1 0.500 0.250/' \
          -e 's/^\(draws: gpu blended: R32G32B32A32_FLOAT:\) .*/\1 0.500 0.250 0.125 0.500/' $want > $exp
      fi
      CHROME="$chrome" PAGE=$page SW_STRICT=1 SW_CLOCK=16667 TIMEOUT=240 timeout 300 node tools/run-chrome.mjs $app $d/draws.exe > $o 2>&1; rc=$?
      if [ $rc != 0 ]; then result chrome $run FAIL "exit $rc: $o"; grep -e '^pisco: [A-Za-z]*Error' -e '^pisco: fatal' $o | head -2 | cut -c1-200
      elif grep -q -e '^gpu: WebGPU error' -e 'no translation' -e '^gpu: pipeline ' -e '^page exception' $o || [ "$(grep '^gpu skipped' $o)" != 'gpu skipped: {"patches: WebGPU has no tessellation":32,"no render target":1}' ]; then result chrome $run FAIL "$(grep -e '^gpu: WebGPU' -e 'no translation' -e '^gpu: pipeline' -e '^page exception' -e '^gpu skipped' $o | head -1 | cut -c1-200)"
      elif [ "$(grep -c '^gpu: a draw without a render target is left out: .*; none bound; its pixel shader writes nothing else; no query counts it$' $o)" != 1 ]; then result chrome $run FAIL "the draw without a target is not named once: $o"
      elif ! grep -q '^gpu sent: .*; 76 copies of views read as uniform buffers or through textures, 8912896 bytes straight from the buffer and 1051904 through a padded one$' $o; then result chrome $run FAIL "not 76 copies of views, 8912896 bytes of them straight from the buffer and 1051904 through a padded one: $(grep -o '[0-9]* copies of views.*' $o)"
      elif ! cmp -s <(lines $o) $exp; then result chrome $run FAIL "prints otherwise than $exp: $o"; diff <(lines $o) $exp | head -6
      elif [ $run = without ] && ! grep -q 'on a device without float32-blendable: written without blending' $o; then result chrome $run FAIL "blending into a 32-bit float target is not said to be dropped: $o"
      else result chrome $run PASS "$(lines $o | grep -c ' gpu ') lines read back as Direct3D 11 draws them$([ $run = without ] && echo ', the 32-bit float targets written without blending'); $(sed -n 's/^gpu: *\(.*\) features: .*/\1/p' $o | head -1)"; fi
    done
    o=$d/chrome-leave.txt; CHROME="$chrome" SW_STRICT=1 SW_CLOCK=16667 TIMEOUT=60 timeout 80 node tools/run-chrome.mjs $app $d/draws.exe --leave > $o 2>&1; rc=$?
    if [ $rc != 0 ] || ! grep -q '^draws: left after 2 frames' $o || ! grep -q '^gpu sent: 2 frames;' $o; then result chrome leave FAIL "exit $rc, $(grep -o '^gpu sent: [0-9]* frames' $o): $o"; else result chrome leave PASS "2 frames of 2 shown"; fi
    o=$d/chrome-nogpu.txt; CHROME="$chrome" CHROME_ARGS="${CHROME_ARGS:+$CHROME_ARGS }--disable-gpu --disable-software-rasterizer" SW_STRICT=1 SW_CLOCK=16667 TIMEOUT=60 timeout 80 node tools/run-chrome.mjs $app $d/draws.exe --leave > $o 2>&1; rc=$?
    if ! grep -q 'gpu: no WebGPU device' $o; then result chrome no-gpu FAIL "the page has WebGPU: $o"
    elif [ $rc != 0 ] || ! grep -q '^draws: left after 2 frames' $o || ! grep -q 'gpu: nothing has read the ring for 10 s' $o; then result chrome no-gpu FAIL "exit $rc: $o"; else result chrome no-gpu PASS "it ends"; fi
    ran=1
  fi
fi
[ $ran = 1 ] || { echo "no part ran"; fail=1; }
[ $fail = 0 ] && echo PASS || echo FAIL; exit $fail
