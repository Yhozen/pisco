#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/gfx/d3d11-queries.sh: the answers of Direct3D 11's queries, which the back end writes while it reads on
# (docs/ezengine.md, "Queries, without waiting"), on fixtures/d3d11-queries: a program of our own for both widths, with
# shaders it writes itself (no game file, no shader compiler, no Wine). Its lines are fixtures/d3d11-queries/expected.txt:
# a query over three batches, begun again before its answer, in the same batch too, over a batch sent in parts, over one
# as long with a buffer to read back, a count and a copy in the first part of such a batch (there with that part's
# answers, before the last part's, a Map that waits for the copy too; an event ended there done only with the whole
# batch, and a buffer used before it then written without waiting: the line with " order "), before a texture mapped
# when the back end is past its copy (there after the Map, one that waits or not, and one that writes), let go before it, 40
# batches of them at once, events and timestamps ended after one, GetData with and without
# D3D11_ASYNC_GETDATA_DONOTFLUSH, a predicate, a read back and a ResizeBuffers while answers are due, and frames that
# ask for an answer two frames later.
# fixtures/d3d11-queries/reads.c is the same for buffers read back (Map of a staging buffer), whose bytes come the same
# way: expected-reads.txt. Copied and mapped at once, twice, in parts, frames later, without waiting, never copied into,
# written by the CPU meanwhile, let go meanwhile, copied on meanwhile, 40 due at once; and that a Map waits for no later
# work than the copy it asks for.
# fixtures/d3d11-queries/build.sh builds it, tools/build-app.sh lifts it on base/windows-x64 and base/windows-x86.
# node    both, strict, in Node: the null back end gives a query one sample a draw (each draws one pixel) 0, 5 and 40 ms
#         after its list ran (SW_GPU_COUNTS), and sends a long batch in parts as the page does, each part's answers
#         that long after the part before: the lines without " gpu ", and at most 16 answers owed at once, reached.
#         Then --leave, which ends the program with 6 answers due: exit 0. The bytes of buffers come so late too; the
#         lines with " order " are asked for at 40 ms only.
#         A loop that asks until an answer is there asks 20,000 times at most, at 40 ms too: the runtime puts it to sleep
#         between the asks. Then --polls, answers 5 ms late, on the host's clock: 900 asks made once each and loops
#         with 10 us of work between two asks, none of which sleeps (the runtime's line, SW_D3D11_STATS).
# chrome  both in headless Chrome (WebGPU): all the lines but the queries' with " order " (a GPU answers its parts as
#         fast as it likes), no WebGPU error, at most 16 answers owed at once, the batch of 1,070 draws sent in 3 parts,
#         the one with a read back sent up to its copy, then in 3 parts, and so each of the three whose first part is
#         asked for first (their second copy in a part), and one with an event alone in 3: 12 parts, 4 cuts; then once
#         more with each read back held until 60 ms after the one before, so that the parts' answers come one after
#         the other however fast the GPU is: every line, the one with " order " too, which the page's own word of how
#         far it is decides; once with each pass in a piece of its own (web/gpu/pieces.js); --leave; and --frames with the device lost at its 20th read back: the program gets its
#         answers and ends. The reads the same, each read back held for 40 ms more, so that 16 are owed however fast
#         the GPU is. With GPU=host the machine's own GPU draws.
# D3D11QUERIES_PARTS=node,chrome chooses the parts (default both). A run where no part ran is a FAIL.
# Environment: MINGW (see build.sh), JOBS (compiles, default 2), CHROME, GPU.
set -uo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd); cd "$root"
if ! command -v timeout > /dev/null; then timeout() { local s=${1%s}; shift; perl -e 'alarm shift; exec @ARGV or exit 127' "$s" "$@"; }; fi
d=out/d3d11-queries; fail=0; ran=0; want=fixtures/d3d11-queries/expected.txt
parts=${D3D11QUERIES_PARTS:-node,chrome}
has() { case ",$parts," in *",$1,"*) return 0;; esac; return 1; }
for x in ${parts//,/ }; do case $x in node|chrome) ;; *) echo "D3D11QUERIES_PARTS: no part $x (node, chrome)"; echo FAIL; exit 1;; esac; done
result() { printf '%-6s %-18s %s%s\n' "$1" "$2" "$3" "${4:+ ($4)}"; [ "$3" = PASS ] || fail=1; }
mkdir -p $d
fixtures/d3d11-queries/build.sh $d > $d.fixture.log 2>&1 || { tail -5 $d.fixture.log; echo "the fixture did not build ($d.fixture.log)"; echo FAIL; exit 1; }
for w in 64:windows-x64 32:windows-x86; do for p in queries reads; do
  n=${w%%:*}; a=app$n; [ $p = reads ] && a=reads$n; app=$d/$a/app.wasm
  if [ ! -f $app ] || [ ! $app -nt $d/$p$n.exe ] || [ -n "$(find rt bases/${w##*:} tools/build-app.sh target/release/lifter -newer $app -print 2>/dev/null | head -1)" ]; then
    env JOBS=${JOBS:-2} BASE=${w##*:} tools/build-app.sh $d/$p$n.exe $d/$a > $d/build-$p$n.log 2>&1 || { tail -5 $d/build-$p$n.log; echo "$p$n.exe did not lift or compile ($d/build-$p$n.log)"; echo FAIL; exit 1; }
  fi
done; done
lines() { grep '^queries: ' "$1" | tr -d '\r'; }
most() { sed -n 's/.*gpu queries: the answers of [0-9]* lists written after the ring was read on, \([0-9]*\) owed at once.*/\1/p' "$1" | head -1; }
# what a run should be: its exit code, its lines (filter: a grep -v for those not asked of it), its answers owed
judge() { # part, name, exit code, output, filter, [slow: read backs were held, the parts are not counted]
  if [ $3 != 0 ]; then result $1 "$2" FAIL "exit $3: $4"
  elif [ -n "$(grep -e '^gpu: WebGPU error' -e '^page exception' "$4" | head -1)" ]; then result $1 "$2" FAIL "$(grep -e '^gpu: WebGPU error' -e '^page exception' "$4" | head -1 | cut -c1-200)"
  elif ! cmp -s <(lines "$4" | grep -v "$5") <(grep -v "$5" $want); then result $1 "$2" FAIL "prints otherwise than $want: $4"; diff <(lines "$4" | grep -v "$5") <(grep -v "$5" $want) | head -6
  elif [ "$(most "$4")" != 16 ]; then result $1 "$2" FAIL "answers owed at once at most: \"$(most "$4")\", not 16: $4"
  elif [ $1 = chrome ] && [ -z "${6:-}" ] && ! grep -q 'gpu queries: .*; 12 parts of lists sent before the list.s end, 4 after a copy the app reads' "$4"; then result $1 "$2" FAIL "not the two batches of 1,070 draws in 3 parts each, the four with a copy to read in 3 after their copy, and the others whole: $(grep -o '[0-9]* parts of lists.*app reads' "$4") ($4)"
  else result $1 "$2" PASS "$(lines "$4" | grep -vc "$5") lines; 16 answers owed at once at most$([ $1 = chrome ] && [ -z "${6:-}" ] && echo "; two batches in 3 parts, four with a copy to read cut after it and in 3 parts")"; fi
}
judge_reads() { # part, name, exit code, output, filter
  local want=fixtures/d3d11-queries/expected-reads.txt
  if [ $3 != 0 ]; then result $1 "$2" FAIL "exit $3: $4"
  elif [ -n "$(grep -e '^gpu: WebGPU error' -e '^page exception' "$4" | head -1)" ]; then result $1 "$2" FAIL "$(grep -e '^gpu: WebGPU error' -e '^page exception' "$4" | head -1 | cut -c1-200)"
  elif ! cmp -s <(grep '^reads: ' "$4" | tr -d '\r' | grep -v "$5") <(grep -v "$5" $want); then result $1 "$2" FAIL "prints otherwise than $want: $4"; diff <(grep '^reads: ' "$4" | tr -d '\r' | grep -v "$5") <(grep -v "$5" $want) | head -6
  elif [ "$(most "$4")" != 16 ] || ! grep -q 'gpu queries: .* of them with bytes of buffers' "$4"; then result $1 "$2" FAIL "not 16 lists' bytes owed at once at most: $(grep -m1 'gpu queries: ' "$4") ($4)"
  else result $1 "$2" PASS "$(grep '^reads: ' "$4" | grep -vc "$5") lines; $(sed -n 's/.*, \([0-9]* of them with bytes of buffers\).*/\1/p' "$4" | head -1)"; fi
}
left() { # part, name, exit code, output
  if [ $3 != 0 ] || ! grep -q -e '^queries: done, 6 answers due' -e '^reads: done, 6 copies due' "$4" || grep -q -e '^gpu: WebGPU error' -e '^page exception' "$4"; then result $1 "$2" FAIL "exit $3: $4"; else result $1 "$2" PASS "ended with 6 answers due"; fi
}
polled() { # name, exit code, output: each of the three kinds of ask that are counted was before the answer nearly always, and no ask slept (the loops with 10 us of work between two asks too)
  local n; n=$(sed -n 's/^queries: polls: 300 answers there after a Map: 300; asked before the answer: \([0-9]*\), \([0-9]*\) and \([0-9]*\).*/\1 \2 \3/p' "$3")
  local sleeps; sleeps=$(sed -n 's/.*d3d11: queries: asked [0-9]* times before the answer was there, slept \([0-9]*\) times for it.*/\1/p' "$3" | tail -1)
  if [ $2 != 0 ] || ! grep -q '^queries: done' "$3"; then result node "$1" FAIL "exit $2: $3"
  elif [ -z "$n" ] || [ -n "$(for i in $n; do [ $i -ge 250 ] || echo $i; done)" ]; then result node "$1" FAIL "not 250 asks of each kind before the answer: \"$n\" ($3)"
  elif [ "$sleeps" != 0 ]; then result node "$1" FAIL "slept \"$sleeps\" times, not 0: $3"
  else result node "$1" PASS "$n asks before the answer, no sleep"; fi
}
if has node; then
  for n in 64 32; do
    for ms in 0 5 40; do
      o=$d/node$n-$ms.txt; SW_GPU_COUNTS=$ms SW_STRICT=1 SW_CLOCK=16667 timeout 120 node web/run-node.mjs $d/app$n/app.wasm $d/queries$n.exe > $o 2>&1
      judge node "queries$n, $ms ms" $? $o "$([ $ms = 40 ] && echo ' gpu ' || echo ' gpu \| order: ')"
      o=$d/node-reads$n-$ms.txt; SW_GPU_COUNTS=$ms SW_STRICT=1 SW_CLOCK=16667 timeout 120 node web/run-node.mjs $d/reads$n/app.wasm $d/reads$n.exe > $o 2>&1
      judge_reads node "reads$n, $ms ms" $? $o "$([ $ms = 40 ] && echo ' gpu ' || echo ' gpu \| order: ')"
    done
    o=$d/node$n-leave.txt; SW_GPU_COUNTS=40 SW_STRICT=1 SW_CLOCK=16667 timeout 120 node web/run-node.mjs $d/app$n/app.wasm $d/queries$n.exe --leave > $o 2>&1; left node "queries$n --leave" $? $o
    o=$d/node$n-polls.txt; SW_GPU_COUNTS=5 SW_D3D11_STATS=1 SW_STRICT=1 timeout 120 node web/run-node.mjs $d/app$n/app.wasm $d/queries$n.exe --polls > $o 2>&1; polled "queries$n --polls" $? $o
    o=$d/node-reads$n-leave.txt; SW_GPU_COUNTS=40 SW_STRICT=1 SW_CLOCK=16667 timeout 120 node web/run-node.mjs $d/reads$n/app.wasm $d/reads$n.exe --leave > $o 2>&1; left node "reads$n --leave" $? $o
  done
  ran=1
fi
if has chrome; then
  chrome=${CHROME:-}; [ -n "$chrome" ] || { [ "$(uname)" = Darwin ] && chrome="/Applications/Google Chrome.app/Contents/MacOS/Google Chrome" || chrome=google-chrome; }
  if [ ! -x "$chrome" ] && ! command -v "$chrome" > /dev/null; then echo "chrome: skipped (no $chrome)"
  else
    for n in 64 32; do for a in "" --leave; do
      o=$d/chrome$n$a.txt; env CHROME="$chrome" SW_STRICT=1 TIMEOUT=240 timeout 300 node tools/run-chrome.mjs $d/app$n/app.wasm $d/queries$n.exe $a > $o 2>&1; rc=$?
      if [ -z "$a" ]; then judge chrome queries$n $rc $o ' order: '; else left chrome "queries$n --leave" $rc $o; fi
      if [ -z "$a" ]; then
        # (a page script that holds each read back until 60 ms after the one before: the answers of a list's parts come
        # one after the other, and the app sees them so only if the page says after each part how far it is)
        slow='const map = GPUBuffer.prototype.mapAsync; let last = Promise.resolve(); GPUBuffer.prototype.mapAsync = function (...a) { const p = map.apply(this, a), was = last; return last = p.then(() => was.catch(() => {})).then(() => new Promise((r) => setTimeout(r, 60))); };'
        o=$d/chrome$n-slow.txt; env CHROME="$chrome" INIT_SCRIPT="$slow" SW_STRICT=1 TIMEOUT=240 timeout 300 node tools/run-chrome.mjs $d/app$n/app.wasm $d/queries$n.exe > $o 2>&1; rc=$?
        judge chrome "queries$n, slow" $rc $o ' no such line ' slow
        # (each pass in a piece of its own, web/gpu/pieces.js: the counts of a query, and the times, are over many submits)
        o=$d/chrome$n-pieces.txt; env CHROME="$chrome" PAGE=pieces=1 SW_STRICT=1 TIMEOUT=240 timeout 300 node tools/run-chrome.mjs $d/app$n/app.wasm $d/queries$n.exe > $o 2>&1; rc=$?
        judge chrome "queries$n, in pieces" $rc $o ' order: '
        grep -q '^gpu pieces: [1-9][0-9]* of [0-9]* submits of lists sent in pieces of 1 passes' $o || result chrome "queries$n, in pieces" FAIL "nothing was sent in pieces: $o"
      fi
      # (a page script that holds each read back for 40 ms more: 16 lists are then owed however fast the GPU is)
      hold='const map = GPUBuffer.prototype.mapAsync; GPUBuffer.prototype.mapAsync = function (...a) { return map.apply(this, a).then(() => new Promise((r) => setTimeout(r, 40))); };'
      o=$d/chrome-reads$n$a.txt; env CHROME="$chrome" INIT_SCRIPT="$hold" SW_STRICT=1 TIMEOUT=240 timeout 300 node tools/run-chrome.mjs $d/reads$n/app.wasm $d/reads$n.exe $a > $o 2>&1; rc=$?
      if [ -z "$a" ]; then judge_reads chrome reads$n $rc $o ' no such line '; else left chrome "reads$n --leave" $rc $o; fi
    done; done
    # (a page script that ends the device at the 20th time a buffer is mapped to be read)
    lose='const ask = GPUAdapter.prototype.requestDevice, map = GPUBuffer.prototype.mapAsync; let n = 0, dev; GPUAdapter.prototype.requestDevice = async function (d) { return dev = await ask.call(this, d); }; GPUBuffer.prototype.mapAsync = function (...a) { const p = map.apply(this, a); if (++n === 20) dev.destroy(); return p; };'
    for n in 64 32; do
      o=$d/chrome$n-lost.txt; env CHROME="$chrome" INIT_SCRIPT="$lose" TIMEOUT=60 timeout 90 node tools/run-chrome.mjs $d/app$n/app.wasm $d/queries$n.exe --frames > $o 2>&1; rc=$?
      if [ $rc != 0 ] || ! grep -q 'gpu: device lost' $o || ! grep -q '^queries: 60 frames, each answer asked for two frames later: 58 of 58 right' $o || ! grep -q '^queries: done' $o; then result chrome "queries$n, lost" FAIL "exit $rc: $o"
      else result chrome "queries$n, lost" PASS "the device lost, every answer given"; fi
      # (a Map whose bytes may not have come says that the device is lost; the program must come to its end)
      o=$d/chrome-reads$n-lost.txt; env CHROME="$chrome" INIT_SCRIPT="$lose" TIMEOUT=60 timeout 90 node tools/run-chrome.mjs $d/reads$n/app.wasm $d/reads$n.exe --frames > $o 2>&1; rc=$?
      if [ $rc != 0 ] || ! grep -q 'gpu: device lost' $o || ! grep -q '^reads: the device is lost, said [0-9]* Maps' $o || ! grep -q '^reads: done' $o; then result chrome "reads$n, lost" FAIL "exit $rc: $o"
      else result chrome "reads$n, lost" PASS "the device lost: $(sed -n 's/^reads: the device is lost, said \([0-9]*\) Maps.*/\1/p' $o) Maps said so, none waited for ever"; fi
    done
    ran=1
  fi
fi
[ $ran = 1 ] || fail=1
[ $fail = 0 ] && echo PASS || { echo FAIL; exit 1; }
