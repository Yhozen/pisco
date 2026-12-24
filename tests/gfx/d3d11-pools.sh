#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/gfx/d3d11-pools.sh: what the GPU back ends send of Direct3D 11's buffers, on fixtures/d3d11-many/pools.c: a
# program of our own that draws 3,072 squares a frame as a game draws a level, from an immutable pool of 65,536 (4 MiB
# of vertices, 1.5 MiB of indices, made once), a default buffer written a square a frame (UpdateSubresource), a dynamic
# ring (Map with NO_OVERWRITE until it is full, then DISCARD) and a dynamic buffer mapped once, each draw with its
# constant buffers written (Map with DISCARD, UpdateSubresource); and that each frame copies a measurement into a
# staging texture and maps the one before without waiting (D3D11_MAP_FLAG_DO_NOT_WAIT). fixtures/d3d11-many/build.sh
# builds it for both widths, tools/build-app.sh lifts pools64.exe on base/windows-x64 and pools32.exe on
# base/windows-x86. Then, each said as PASS or FAIL:
# node    both, strict, in Node (the null GPU back end, which counts what the page's would send: web/gpu/sent.js),
#         12 frames, with SW_GPU_VERIFY=1: exit 0, the lines of fixtures/d3d11-many/expected-pools.txt without those
#         of the GPU (" gpu "), a Map without waiting answered DXGI_ERROR_WAS_STILL_DRAWING, no write the front end did
#         not report, and the account: the first frame sends the pools (at least 5.5 MiB), the frames after it less
#         than 2 MiB each (Direct3D 11's buffers sent each time a segment read them: 21 MiB a frame). Then pools32.exe
#         --late, which writes a vertex of the buffer mapped once with no Map, after it has waited for the GPU to have
#         the first write (else the new value is the first one sent): SW_GPU_VERIFY must say it. Then both
#         with --deferred (the squares recorded on a deferred context by a second thread, a command list a frame that
#         the immediate context executes): the lines of expected-pools.txt without the GPU's and the one that counts
#         the ring's maps, no write not reported.
# chrome  both in headless Chrome (WebGPU), 12 frames, SW_GPU_VERIFY=1: all of expected-pools.txt's lines (the
#         frame's checksum and 10 cells, the measurements all right), no WebGPU error, no write not reported; and
#         both with --deferred: the same frame (its checksum and cells), as the lines without the ring's count say.
# (The lines with " deferred:" are printed with --deferred only.)
# D3D11POOLS_PARTS=node,chrome chooses the parts (default both). A run where no part ran is a FAIL.
# Environment: MINGW (see build.sh), JOBS (compiles, default 2), CHROME.
set -uo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd); cd "$root"
if ! command -v timeout > /dev/null; then timeout() { local s=${1%s}; shift; perl -e 'alarm shift; exec @ARGV or exit 127' "$s" "$@"; }; fi
d=out/d3d11-many; fail=0; ran=0; want=fixtures/d3d11-many/expected-pools.txt
parts=${D3D11POOLS_PARTS:-node,chrome}
has() { case ",$parts," in *",$1,"*) return 0;; esac; return 1; }
for x in ${parts//,/ }; do case $x in node|chrome) ;; *) echo "D3D11POOLS_PARTS: no part $x (node, chrome)"; echo FAIL; exit 1;; esac; done
result() { printf '%-6s %-14s %s%s\n' "$1" "$2" "$3" "${4:+ ($4)}"; [ "$3" = PASS ] || fail=1; }
mkdir -p $d
fixtures/d3d11-many/build.sh $d > $d.fixture.log 2>&1 || { tail -5 $d.fixture.log; echo "the fixture did not build ($d.fixture.log)"; echo FAIL; exit 1; }
for w in 64:windows-x64 32:windows-x86; do
  n=${w%%:*}; app=$d/pools$n/app.wasm
  if [ ! -f $app ] || [ ! $app -nt $d/pools$n.exe ] || [ -n "$(find rt bases/${w##*:} tools/build-app.sh target/release/lifter -newer $app -print 2>/dev/null | head -1)" ]; then
    env JOBS=${JOBS:-2} BASE=${w##*:} tools/build-app.sh $d/pools$n.exe $d/pools$n > $d/build-pools$n.log 2>&1 || { tail -5 $d/build-pools$n.log; echo "pools$n.exe did not lift or compile ($d/build-pools$n.log)"; echo FAIL; exit 1; }
  fi
done
lines() { grep '^pools: ' "$1" | tr -d '\r' | grep -v 'measurements there when first asked for'; }
same() { local out=$1; shift; local drop=(-e '^$'); for p in "$@"; do drop+=(-e "$p"); done; cmp -s <(lines "$out" | grep -v "${drop[@]}") <(grep -v "${drop[@]}" $want); }
differ() { local out=$1; shift; local drop=(-e '^$'); for p in "$@"; do drop+=(-e "$p"); done; diff <(lines "$out" | grep -v "${drop[@]}") <(grep -v "${drop[@]}" $want) | head -4; }
# the account's line: "gpu sent: <n> frames; the first <KiB> KiB, then <KiB> KiB a frame (...)"
first() { sed -n 's/.*gpu sent: [0-9]* frames; the first \([0-9.]*\) KiB.*/\1/p' "$1" | head -1; }
then_() { sed -n 's/.*gpu sent: .*, then \([0-9.]*\) KiB a frame.*/\1/p' "$1" | head -1; }
missed() { sed -n 's/.*SW_GPU_VERIFY compared .*, \([0-9]*\) writes not reported.*/\1/p' "$1" | head -1; }

if has node; then
  for n in 64 32; do
    o=$d/node-pools$n.txt
    SW_STRICT=1 SW_CLOCK=16667 SW_GPU_VERIFY=1 timeout 600 node web/run-node.mjs $d/pools$n/app.wasm $d/pools$n.exe --frames 12 > $o 2>&1; rc=$?
    f=$(first $o); t=$(then_ $o); m=$(missed $o)
    if [ $rc != 0 ]; then result node pools$n FAIL "exit $rc: $o"
    elif ! same $o ' gpu ' ' deferred:'; then result node pools$n FAIL "prints otherwise than $want: $o"; differ $o ' gpu ' ' deferred:'
    elif [ "$m" != 0 ]; then result node pools$n FAIL "SW_GPU_VERIFY found ${m:-no account of} writes not reported: $(grep -m1 'SW_GPU_VERIFY:' $o | cut -c1-200) ($o)"
    elif [ -z "$f" ] || [ -z "$t" ] || ! awk -v f="$f" -v t="$t" 'BEGIN { exit !(f >= 5632 && t < 2048) }'; then result node pools$n FAIL "sent ${f:-?} KiB the first frame and ${t:-?} KiB a frame after it, not the pools once ($o)"
    else result node pools$n PASS "the pools sent once: $f KiB the first frame, $t KiB a frame after it; $(lines $o | grep -c .) lines, DO_NOT_WAIT answered DXGI_ERROR_WAS_STILL_DRAWING, no write not reported"; fi
  done
  o=$d/node-pools32-late.txt
  SW_STRICT=1 SW_CLOCK=16667 SW_GPU_VERIFY=1 timeout 600 node web/run-node.mjs $d/pools32/app.wasm $d/pools32.exe --frames 12 --late > $o 2>&1; rc=$?
  m=$(missed $o)
  if [ $rc != 0 ]; then result node "pools32 --late" FAIL "exit $rc: $o"
  elif [ "${m:-0}" = 0 ] || ! grep -q 'SW_GPU_VERIFY: buffer [0-9]* (dynamic), byte [0-9]*: .* no write of it reported (Unmap)' $o; then result node "pools32 --late" FAIL "SW_GPU_VERIFY did not say the write made with no Map ($o)"
  else result node "pools32 --late" PASS "SW_GPU_VERIFY said it: $(grep -m1 -o 'buffer [0-9]* (dynamic), byte [0-9]*: [0-9]* in guest memory, [0-9]* on the GPU' $o)"; fi
  for n in 64 32; do
    o=$d/node-pools$n-deferred.txt
    SW_STRICT=1 SW_CLOCK=16667 SW_GPU_VERIFY=1 timeout 600 node web/run-node.mjs $d/pools$n/app.wasm $d/pools$n.exe --frames 12 --deferred > $o 2>&1; rc=$?
    m=$(missed $o)
    if [ $rc != 0 ]; then result node "pools$n --deferred" FAIL "exit $rc: $o"
    elif ! same $o ' gpu ' ' frames of '; then result node "pools$n --deferred" FAIL "prints otherwise than $want: $o"; differ $o ' gpu ' ' frames of '
    elif [ "$m" != 0 ]; then result node "pools$n --deferred" FAIL "SW_GPU_VERIFY found ${m:-no account of} writes not reported ($o)"
    else result node "pools$n --deferred" PASS "12 lists from a second thread executed, the states kept and cleared as asked; sent $(first $o) KiB the first frame, $(then_ $o) KiB a frame after it, no write not reported"; fi
  done
  ran=1
fi

if has chrome; then
  chrome=${CHROME:-}; [ -n "$chrome" ] || { [ "$(uname)" = Darwin ] && chrome="/Applications/Google Chrome.app/Contents/MacOS/Google Chrome" || chrome=google-chrome; }
  if [ ! -x "$chrome" ] && ! command -v "$chrome" > /dev/null; then echo "chrome: skipped (no $chrome)"
  else
    for n in 64 32; do
      o=$d/chrome-pools$n.txt
      CHROME="$chrome" SW_STRICT=1 SW_CLOCK=16667 SW_GPU_VERIFY=1 TIMEOUT=540 timeout 600 node tools/run-chrome.mjs $d/pools$n/app.wasm $d/pools$n.exe --frames 12 > $o 2>&1; rc=$?
      m=$(missed $o)
      if [ $rc != 0 ]; then result chrome pools$n FAIL "exit $rc: $o"
      elif grep -q -e '^gpu: WebGPU error' -e 'no translation' -e '^gpu: pipeline ' -e '^page exception' $o; then result chrome pools$n FAIL "WebGPU refused something: $(grep -e '^gpu: WebGPU' -e 'no translation' -e '^gpu: pipeline' -e '^page exception' $o | head -1 | cut -c1-200)"
      elif ! same $o ' deferred:'; then result chrome pools$n FAIL "prints otherwise than $want: $o"; differ $o ' deferred:'
      elif [ "$m" != 0 ]; then result chrome pools$n FAIL "SW_GPU_VERIFY found ${m:-no account of} writes not reported ($o)"
      else result chrome pools$n PASS "$(lines $o | sed -n 's/^pools: gpu frame \(.*\)/the frame read back: \1/p'), the measurements all right; sent $(first $o) KiB the first frame, $(then_ $o) KiB a frame after it"; fi
      o=$d/chrome-pools$n-deferred.txt
      CHROME="$chrome" SW_STRICT=1 SW_CLOCK=16667 SW_GPU_VERIFY=1 TIMEOUT=540 timeout 600 node tools/run-chrome.mjs $d/pools$n/app.wasm $d/pools$n.exe --frames 12 --deferred > $o 2>&1; rc=$?
      m=$(missed $o)
      if [ $rc != 0 ]; then result chrome "pools$n --deferred" FAIL "exit $rc: $o"
      elif grep -q -e '^gpu: WebGPU error' -e 'no translation' -e '^gpu: pipeline ' -e '^page exception' $o; then result chrome "pools$n --deferred" FAIL "WebGPU refused something ($o)"
      elif ! same $o ' frames of '; then result chrome "pools$n --deferred" FAIL "prints otherwise than $want: $o"; differ $o ' frames of '
      elif [ "$m" != 0 ]; then result chrome "pools$n --deferred" FAIL "SW_GPU_VERIFY found ${m:-no account of} writes not reported ($o)"
      else result chrome "pools$n --deferred" PASS "drawn from command lists: $(lines $o | sed -n 's/^pools: gpu frame \(.*\)/the frame read back: \1/p'), the same as drawn on the immediate context"; fi
    done
    ran=1
  fi
fi
[ $ran = 1 ] || { echo "no part ran"; fail=1; }
[ $fail = 0 ] && echo PASS || echo FAIL; exit $fail
