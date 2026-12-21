#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/gfx/gpu-replay.sh: GPU captures and their replays (web/gpu/capture.js, tools/gpu-replay.mjs) on two programs
# of our own, fixtures/d3d11-many (built and lifted as tests/gfx/d3d11-many.sh and d3d11-pools.sh build them):
# many64.exe (309 shaders, 365 draws a frame, a texture's levels made by GenerateMips once) and pools32.exe (3,072
# draws a frame from a 5.5 MiB pool, 32-bit). Each capture is of 3 frames after some, so what the window reads of
# objects made before it comes from the prologue. Each said as PASS or FAIL:
# node    many64.exe in Node with SW_GPU_TRACE, captured after present 30; replayed by the null back end with its own
#         trace: the window's lines the same as the live run's (addresses and all), but for the `sent` lines (what a
#         back end compares of a buffer the app's thread is writing meanwhile is not the same twice). pools32.exe
#         captured after present 8 and replayed: 3 frames, 9,216 draws, nothing inconsistent. A capture folder
#         outside out/ is refused. And tests/replay.mjs: a replay whose back end stops says where it stands; the null
#         back end wakes the ring's writer a few times for 3,000 records that wait for nothing, not once each, and
#         writes its trace as it did. A replay takes a few seconds; one still there after 150 s is ended, and what it
#         said last is in its FAIL line.
# chrome  the same two captured in headless Chrome (the page's back end), the frame the window ends on saved as
#         gpu-capture.png, and replayed in Chrome: the replay's last frame (gpu-replay.png) the same bytes. And
#         many64.exe's capture from Node replayed in Chrome: the same picture as the page's.
# GPU_REPLAY_PARTS=node,chrome chooses the parts (default both). A run where no part ran is a FAIL.
# Environment: MINGW (see fixtures/d3d11-many/build.sh), JOBS (compiles, default 2), CHROME.
# The captures are written under out/gpu-replay/ (a capture holds a program's data: out/ only, never committed).
set -uo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd); cd "$root"
if ! command -v timeout > /dev/null; then timeout() { local s=${1%s}; shift; perl -e 'alarm shift; exec @ARGV or exit 127' "$s" "$@"; }; fi
d=out/d3d11-many; o=out/gpu-replay; fail=0; ran=0
parts=${GPU_REPLAY_PARTS:-node,chrome}
has() { case ",$parts," in *",$1,"*) return 0;; esac; return 1; }
for x in ${parts//,/ }; do case $x in node|chrome) ;; *) echo "GPU_REPLAY_PARTS: no part $x (node, chrome)"; echo FAIL; exit 1;; esac; done
result() { printf '%-6s %-22s %s%s\n' "$1" "$2" "$3" "${4:+ ($4)}"; [ "$3" = PASS ] || fail=1; }
last() { grep -v '^$' "$1" | tail -1 | cut -c1-300; }   # the last thing a run said
mkdir -p $d $o
fixtures/d3d11-many/build.sh $d > $d.fixture.log 2>&1 || { tail -5 $d.fixture.log; echo "the fixture did not build ($d.fixture.log)"; echo FAIL; exit 1; }
for a in app64:many64:windows-x64 pools32:pools32:windows-x86; do
  IFS=: read -r out exe base <<< "$a"; app=$d/$out/app.wasm
  if [ ! -f $app ] || [ ! $app -nt $d/$exe.exe ] || [ -n "$(find rt bases/$base tools/build-app.sh target/release/lifter -newer $app -print 2>/dev/null | head -1)" ]; then
    env JOBS=${JOBS:-2} BASE=$base tools/build-app.sh $d/$exe.exe $d/$out > $d/build-$out.log 2>&1 || { tail -5 $d/build-$out.log; echo "$exe.exe did not lift or compile ($d/build-$out.log)"; echo FAIL; exit 1; }
  fi
done
# the trace's lines from after present $2 to present $3 (the first trace line of a frame follows a "present" line)
window() { awk -v a="$2" -v b="$3" 'BEGIN { p = a == 0 } /^present /{n++; if (n==b) {print; exit}; if (n==a) {p=1; next}} p' "$1" | grep -v '^sent '; }

if has node; then
  ran=1
  rm -rf $o/many64-node $o/pools32-node
  SW_STRICT=1 SW_CLOCK=16667 SW_GPU_TRACE=$o/many64-live.trace SW_GPU_CAPTURE=$o/many64-node SW_GPU_CAPTURE_FROM=30 SW_GPU_CAPTURE_FRAMES=3 timeout 600 node web/run-node.mjs $d/app64/app.wasm $d/many64.exe --frames 60 > $o/many64-node.txt 2>&1; rc=$?
  SW_GPU_TRACE=$o/many64-replay.trace timeout 150 node tools/gpu-replay.mjs $o/many64-node > $o/many64-replay.txt 2>&1; rr=$?
  live=$(window $o/many64-live.trace 30 33 | wc -l | tr -d ' ')
  if [ $rc != 0 ] || [ ! -f $o/many64-node/gpu.cap ]; then result node "many64 capture" FAIL "exit $rc, no capture: $o/many64-node.txt"
  elif [ $rr != 0 ] || ! grep -q '^replay: 3 frames.* 1095 draws; 0 records inconsistent' $o/many64-replay.txt; then result node "many64 replay" FAIL "exit $rr: $o/many64-replay.txt: $(last $o/many64-replay.txt)"
  elif ! cmp -s <(window $o/many64-live.trace 30 33) <(window $o/many64-replay.trace 0 3 | tail -n "$live"); then result node "many64 replay" FAIL "its trace is not the live run's: diff <(window $o/many64-live.trace 30 33) <(window $o/many64-replay.trace 0 3)"
  else result node "many64 replay" PASS "frames 31 to 33: the same $live lines of the trace as the live run's, $(sed -n 's/.*the window begins after present 30: \([0-9]*\) records kept.*/\1/p' $o/many64-node.txt) records of the prologue kept"; fi
  SW_STRICT=1 SW_CLOCK=16667 SW_GPU_CAPTURE=$o/pools32-node SW_GPU_CAPTURE_FROM=8 SW_GPU_CAPTURE_FRAMES=3 timeout 600 node web/run-node.mjs $d/pools32/app.wasm $d/pools32.exe --frames 12 > $o/pools32-node.txt 2>&1; rc=$?
  timeout 150 node tools/gpu-replay.mjs $o/pools32-node > $o/pools32-replay.txt 2>&1; rr=$?
  if [ $rc != 0 ] || [ $rr != 0 ] || ! grep -q '^replay: 3 frames.* 9216 draws; 0 records inconsistent' $o/pools32-replay.txt; then result node "pools32 replay" FAIL "exit $rc, $rr: $o/pools32-node.txt, $o/pools32-replay.txt: $(last $o/pools32-replay.txt)"
  else result node "pools32 replay" PASS "$(grep -m1 '^replay: 3 frames, ' $o/pools32-replay.txt | sed 's/^replay: //; s/; no picture.*//')"; fi
  SW_GPU_CAPTURE=/tmp/pisco-gpu-capture timeout 60 node web/run-node.mjs $d/app64/app.wasm $d/many64.exe --frames 1 > $o/outside.txt 2>&1; rc=$?
  if [ $rc = 2 ] && grep -q 'is not inside out/' $o/outside.txt && [ ! -e /tmp/pisco-gpu-capture ]; then result node "a folder outside out/" PASS "refused"
  else result node "a folder outside out/" FAIL "exit $rc: $o/outside.txt"; fi
  if timeout 60 node tests/replay.mjs > $o/replay-test.txt 2>&1; then result node "tests/replay.mjs" PASS "a replay that stops says the record, the tail and the head; the null back end's reader and trace"
  else result node "tests/replay.mjs" FAIL "$o/replay-test.txt: $(grep FAIL $o/replay-test.txt | head -1)"; fi
fi

if has chrome; then
  ran=1
  for a in app64:many64:30:60 pools32:pools32:8:12; do
    IFS=: read -r out exe from frames <<< "$a"; c=$o/$exe-page; shot=$d/$out/shots/gpu-capture.png
    rm -rf $c $shot
    SW_CLOCK=16667 TIMEOUT=300 SW_GPU_CAPTURE=$c SW_GPU_CAPTURE_FROM=$from SW_GPU_CAPTURE_FRAMES=3 timeout 360 node tools/run-chrome.mjs $d/$out/app.wasm $d/$exe.exe --frames $frames > $c.txt 2>&1; rc=$?
    TIMEOUT=300 timeout 360 node tools/gpu-replay.mjs --chrome $c > $c-replay.txt 2>&1; rr=$?
    if [ $rc != 0 ] || [ ! -f $shot ] || [ ! -f $c/gpu.cap ]; then result chrome "$exe capture" FAIL "exit $rc, no capture or no shot: $c.txt"
    elif [ $rr != 0 ] || [ ! -f $c/shots/gpu-replay.png ]; then result chrome "$exe replay" FAIL "exit $rr: $c-replay.txt"
    elif ! cmp -s $shot $c/shots/gpu-replay.png; then result chrome "$exe replay" FAIL "its picture is not the live run's: $shot, $c/shots/gpu-replay.png"
    else result chrome "$exe replay" PASS "the same picture as the live run's ($(grep -m1 'replay picture' $c-replay.txt | sed 's/.*frame, //; s/, saved.*//')); $(grep -m1 '^replay: 3 frames, ' $c-replay.txt | sed 's/^replay: 3 frames, //; s/; 0 WebGPU.*//')"; fi
  done
  if [ ! -f $o/many64-node/capture.json ]; then   # (the node part's capture, made here when that part did not run)
    SW_CLOCK=16667 SW_GPU_CAPTURE=$o/many64-node SW_GPU_CAPTURE_FROM=30 SW_GPU_CAPTURE_FRAMES=3 timeout 600 node web/run-node.mjs $d/app64/app.wasm $d/many64.exe --frames 60 > $o/many64-node.txt 2>&1
  fi
  if [ -f $o/many64-node/capture.json ]; then
    TIMEOUT=300 timeout 360 node tools/gpu-replay.mjs --chrome $o/many64-node > $o/many64-node-chrome.txt 2>&1; rr=$?
    if [ $rr = 0 ] && cmp -s $d/app64/shots/gpu-capture.png $o/many64-node/shots/gpu-replay.png; then result chrome "many64 from Node" PASS "the Node host's capture draws the page's picture"
    else result chrome "many64 from Node" FAIL "exit $rr: $o/many64-node-chrome.txt"; fi
  else result chrome "many64 from Node" FAIL "no capture from Node: $o/many64-node.txt"; fi
fi
[ $ran = 1 ] || { echo "no part ran"; fail=1; }
[ $fail = 0 ] && echo PASS || echo FAIL
exit $fail
