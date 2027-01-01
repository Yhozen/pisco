#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/gfx/d3d11-formats.sh: what stood between a Direct3D 11 game of 2016 presenting frames and its menu being
# drawn in a page, on fixtures/d3d11-formats: a 32-bit program of our own, marked large-address-aware, run from a
# folder (no image). It reserves memory until a region is above 2 GiB and starts a thread, which sleeps, waits and
# reads files there: one of the system drive (WINDOWS/system32 below the folder), and one of 65 MiB in four places
# and then 1,000 times in a row.
# Then it draws into a render target of signed bytes (R8G8B8A8_SNORM), shows that, a texture of alpha only
# (A8_UNORM) and a block-compressed one of 2048 x 4096 (BC3_UNORM, 8 MiB), and reads the frame back. After its last
# frame it reads single texels of textures: of an array of 1,020 layers, and of the smallest levels of a
# block-compressed one after a copy. No game file, no shader compiler: fixtures/d3d11-formats/build.sh builds it,
# tools/build-app.sh lifts it on base/windows-x86. Each part is said as PASS or FAIL:
# node    strict in Node (the null GPU back end): exit 0, the lines of fixtures/d3d11-formats/expected.txt without
#         those of the GPU (" gpu "), its twelve shaders translated at run time, no record inconsistent.
#         With a session of one shot (fixtures/d3d11-formats/shot.json) and SW_GPU_CAPTURE_AT=here: the two frames
#         after the shot's are captured, and the null back end draws them again: 8 draws, no record inconsistent.
#         And built with fixtures/d3d11-formats/display/recipe.toml, which names a display of 1300x760: the DXGI
#         output offers the listed sizes that fit it and its own last, and nothing else it prints differs.
#         And formats.exe --list: a folder's names, which the host writes into a block above 2 GiB.
# chrome  in headless Chrome (WebGPU): all of expected.txt's lines (the 22 pixels read back), no WebGPU error, no
#         exception in the page, and the large file read by pieces, not a request a read: fewer than 200 requests
#         in all (NET=1; the program reads it 1,004 times).
#         And two of its frames, captured in that run (SW_GPU_CAPTURE), drawn again by tools/gpu-replay.mjs --chrome:
#         no exception, the same picture. A replay's memory ends where the GPU ring ends, so a back end that reads
#         past a record is caught there (the block-compressed texture's write was read as four times its bytes).
#         With GPU=host the machine's own GPU draws: one that can draw into signed bytes does (texture-formats-tier1),
#         the others draw into 16-bit floats; the pixels are the same.
# D3D11FORMATS_PARTS=node,chrome chooses the parts (default both). A run where no part ran is a FAIL.
# Environment: MINGW (see build.sh), JOBS (compiles, default 2), CHROME, GPU.
set -uo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd); cd "$root"
if ! command -v timeout > /dev/null; then timeout() { local s=${1%s}; shift; perl -e 'alarm shift; exec @ARGV or exit 127' "$s" "$@"; }; fi
d=out/d3d11-formats; fail=0; ran=0; want=fixtures/d3d11-formats/expected.txt
parts=${D3D11FORMATS_PARTS:-node,chrome}
has() { case ",$parts," in *",$1,"*) return 0;; esac; return 1; }
for x in ${parts//,/ }; do case $x in node|chrome) ;; *) echo "D3D11FORMATS_PARTS: no part $x (node, chrome)"; echo FAIL; exit 1;; esac; done
result() { printf '%-6s %-10s %s%s\n' "$1" "$2" "$3" "${4:+ ($4)}"; [ "$3" = PASS ] || fail=1; }
mkdir -p $d
fixtures/d3d11-formats/build.sh $d > $d.fixture.log 2>&1 || { tail -5 $d.fixture.log; echo "the fixture did not build ($d.fixture.log)"; echo FAIL; exit 1; }
app=$d/app/app.wasm
if [ ! -f $app ] || [ ! $app -nt $d/formats.exe ] || [ -n "$(find rt bases/windows-x86 tools/build-app.sh target/release/lifter -newer $app -print 2>/dev/null | head -1)" ]; then
  env JOBS=${JOBS:-2} BASE=windows-x86 tools/build-app.sh $d/formats.exe $d/app > $d/build.log 2>&1 || { tail -5 $d/build.log; echo "formats.exe did not lift or compile ($d/build.log)"; echo FAIL; exit 1; }
fi
lines() { grep '^formats: ' "$1" | tr -d '\r'; }

if has node; then
  o=$d/node.txt
  SW_STRICT=1 SW_CLOCK=16667 timeout 300 node web/run-node.mjs $app $d/formats.exe > $o 2>&1; rc=$?
  t=$(grep -c 'translated at run time' $o)
  if [ $rc != 0 ]; then result node formats FAIL "exit $rc: $o"
  elif ! cmp -s <(lines $o | grep -v ' gpu ') <(grep -v ' gpu ' $want); then result node formats FAIL "prints otherwise than $want: $o"; diff <(lines $o | grep -v ' gpu ') <(grep -v ' gpu ' $want) | head -4
  elif [ "$t" != 12 ] || grep -q 'no translation' $o; then result node formats FAIL "$t of its 12 shaders translated at run time: $o"
  elif ! grep -q '^pisco: gpu (null back end): .* 8 presents; 0 of the records were inconsistent$' $o; then result node formats FAIL "$(grep '^pisco: gpu (null' $o | head -1)"
  else result node formats PASS "$(lines $o | grep -vc ' gpu ') lines: memory above 2 GiB, a thread there, files read into it; 12 shaders translated, 8 presents, all records consistent"; fi
  # a folder listed into memory above 2 GiB (formats.exe --list): the host is given the address of the block
  o=$d/node-list.txt; SW_STRICT=1 timeout 60 node web/run-node.mjs $app $d/formats.exe --list > $o 2>&1; rc=$?
  if [ $rc = 0 ] && grep -q "^formats: a folder listed: 5 names, 5 of them of 200 letters; blocks of the list's size above 2 GiB: 2 of 2" $o; then result node list PASS "a folder's names written above 2 GiB"
  else result node list FAIL "exit $rc: $(grep -e 'Error' -e 'a folder listed' $o | head -1 | cut -c1-200) ($o)"; fi
  # a capture that a session's shot starts (SW_GPU_CAPTURE_AT), drawn again by the null back end
  c=$d/capture-at; o=$d/node-at.txt; rm -rf $c
  SW_STRICT=1 SW_CLOCK=16667 SW_SESSION=fixtures/d3d11-formats/shot.json SW_GPU_CAPTURE=$c SW_GPU_CAPTURE_AT=here SW_GPU_CAPTURE_FRAMES=2 timeout 300 node web/run-node.mjs $app $d/formats.exe > $o 2>&1; rc=$?
  timeout 300 node tools/gpu-replay.mjs $c > $d/replay-at.txt 2>&1; rr=$?
  at=$(sed -n 's/^pisco: checkpoint here frame \([0-9]*\).*/\1/p' $o | head -1)
  if [ $rc != 0 ] || [ -z "$at" ]; then result node "shot" FAIL "exit $rc, no checkpoint: $o"
  elif ! grep -q "^pisco: gpu capture: the window begins after present $at:" $o || ! grep -q '"shot": "here"' $c/capture.json || ! grep -q '"complete": true' $c/capture.json; then result node "shot" FAIL "the window did not begin after the shot's frame $at: $o, $c/capture.json"
  elif [ $rr != 0 ] || ! grep -q '^replay: 2 frames, .* 8 draws; 0 records inconsistent' $d/replay-at.txt; then result node "shot" FAIL "exit $rr: $d/replay-at.txt"
  else result node "shot" PASS "SW_GPU_CAPTURE_AT: the two frames after a session's shot (its frame $at) captured and drawn again: 8 draws"; fi
  # the same program where the recipe names a display
  app2=$d/app-display/app.wasm; o=$d/node-display.txt; sizes='formats: display: 4 sizes: 640x480 800x600 1280x720 1300x760; the closest to 1920x1200 is 1300x760'
  if [ ! -f $app2 ] || [ ! $app2 -nt $d/formats.exe ] || [ ! $app2 -nt fixtures/d3d11-formats/display/recipe.toml ] || [ -n "$(find rt bases/windows-x86 tools/build-app.sh target/release/lifter target/release/pisco -newer $app2 -print 2>/dev/null | head -1)" ]; then
    env JOBS=${JOBS:-2} RECIPE=fixtures/d3d11-formats/display/recipe.toml tools/build-app.sh $d/formats.exe $d/app-display > $d/build-display.log 2>&1 || { tail -5 $d/build-display.log; echo "formats.exe did not lift or compile with its recipe ($d/build-display.log)"; echo FAIL; exit 1; }
  fi
  SW_STRICT=1 SW_CLOCK=16667 timeout 300 node web/run-node.mjs $app2 $d/formats.exe > $o 2>&1; rc=$?
  if [ $rc != 0 ]; then result node display FAIL "exit $rc: $o"
  elif [ "$(lines $o | grep ' display: ')" != "$sizes" ]; then result node display FAIL "$(lines $o | grep ' display: ') ($o)"
  elif ! cmp -s <(lines $o | grep -v -e ' gpu ' -e ' display: ') <(grep -v -e ' gpu ' -e ' display: ' $want); then result node display FAIL "its other lines differ from $want: $o"
  else result node display PASS "on a display of 1300x760: $(lines $o | sed -n 's/^formats: display: //p')"; fi
  ran=1
fi

if has chrome; then
  chrome=${CHROME:-}; [ -n "$chrome" ] || { [ "$(uname)" = Darwin ] && chrome="/Applications/Google Chrome.app/Contents/MacOS/Google Chrome" || chrome=google-chrome; }
  if [ ! -x "$chrome" ] && ! command -v "$chrome" > /dev/null; then echo "chrome: skipped (no $chrome)"
  else
    o=$d/chrome.txt; c=$d/capture; shot=$d/app/shots/gpu-capture.png
    rm -rf $c $shot
    CHROME="$chrome" NET=1 SW_STRICT=1 SW_CLOCK=16667 SW_GPU_CAPTURE=$c SW_GPU_CAPTURE_FROM=4 SW_GPU_CAPTURE_FRAMES=2 TIMEOUT=240 timeout 300 node tools/run-chrome.mjs $app $d/formats.exe > $o 2>&1; rc=$?
    reqs=$(sed -n 's/^network: \([0-9]*\) requests.*/\1/p' $o)
    if [ $rc != 0 ]; then result chrome formats FAIL "exit $rc: $o"; grep -e '^pisco: [A-Za-z]*Error' -e '^pisco: fatal' $o | head -2 | cut -c1-200
    elif grep -q -e '^gpu: WebGPU error' -e 'no translation' -e '^gpu: pipeline ' -e '^page exception' $o; then result chrome formats FAIL "WebGPU refused something: $(grep -e '^gpu: WebGPU' -e 'no translation' -e '^gpu: pipeline' -e '^page exception' $o | head -1 | cut -c1-200)"
    elif ! cmp -s <(lines $o) $want; then result chrome formats FAIL "prints otherwise than $want: $o"; diff <(lines $o) $want | head -4
    elif [ -z "$reqs" ] || [ "$reqs" -ge 200 ]; then result chrome formats FAIL "${reqs:-no count of} requests: the file of 65 MiB is not read by pieces ($o)"
    else result chrome formats PASS "$(lines $o | sed -n 's/^formats: gpu the signed target: drawn \([0-9 ]*\) (.*cleared \([0-9 ]*\) (.*/signed bytes drawn \1 and cleared \2/p'); alpha only $(lines $o | sed -n 's/^formats: gpu the alpha-only texture over 51 102 153: //p'); $reqs requests; $(grep -q 'made as rgba16float' $o && echo 'the target made as rgba16float' || echo 'the target as rgba8snorm')"; fi
    if [ $rc = 0 ]; then
      CHROME="$chrome" TIMEOUT=240 timeout 300 node tools/gpu-replay.mjs --chrome $c > $d/replay.txt 2>&1; rr=$?
      if [ ! -f $c/gpu.cap ] || [ ! -f $shot ]; then result chrome replay FAIL "no capture or no picture of it: $o"
      elif [ $rr != 0 ] || grep -q -e '^page exception' -e '^gpu: WebGPU error' $d/replay.txt || [ ! -f $c/shots/gpu-replay.png ]; then result chrome replay FAIL "exit $rr: $(grep -m1 -e '^page exception' -e '^gpu: WebGPU error' $d/replay.txt | cut -c1-160) ($d/replay.txt)"
      elif ! cmp -s $shot $c/shots/gpu-replay.png; then result chrome replay FAIL "its picture is not the live run's: $shot, $c/shots/gpu-replay.png"
      else result chrome replay PASS "frames 5 and 6 drawn again from their capture: the same picture, $(grep -m1 '^replay: 2 frames, ' $d/replay.txt | sed 's/^replay: 2 frames, //; s/; 0 WebGPU.*//')"; fi
    fi
    # an image's other starts (docs/spec/recipe.md#starts), by the page's &start=
    img=$d/image-display; o=$d/image-display.txt
    if [ ! -f target/release/pisco ]; then echo "chrome starts: not run (no target/release/pisco)"
    elif ! target/release/pisco build fixtures/d3d11-formats/display --yes --out $img > $o 2>&1; then result chrome starts FAIL "the image was not built: $o"
    else
      said=""; for s in list never none; do CHROME="$chrome" PAGE=start=$s TIMEOUT=60 timeout 100 node tools/run-chrome.mjs $img > $d/start-$s.txt 2>&1 || true; done
      node web/run-node.mjs $d/app/app.wasm $d/formats.exe --list > $d/list-node.txt 2>&1
      grep -q '^formats: ' $d/list-node.txt && cmp -s <(lines $d/start-list.txt) <(lines $d/list-node.txt) || said="start=list did not get --list: $d/start-list.txt"
      grep -q 'Never: this browser or its graphics card lacks no-such-feature' $d/start-never.txt && ! grep -q '^formats: ' $d/start-never.txt || said="start=never was not refused for its feature: $d/start-never.txt"
      grep -q 'has no start "none" (it has list, never)' $d/start-none.txt && ! grep -q '^formats: ' $d/start-none.txt || said="start=none was not refused: $d/start-none.txt"
      if [ -n "$said" ]; then result chrome starts FAIL "$said"; else result chrome starts PASS "one start got its arguments; one without its feature and one that is not there were refused"; fi
    fi
    ran=1
  fi
fi
[ $ran = 1 ] || { echo "no part ran"; fail=1; }
[ $fail = 0 ] && echo PASS || echo FAIL; exit $fail
