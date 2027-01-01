#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/threads-end.sh: what a guest thread held goes with it, and what it did last is kept, on fixtures/threads-end (a
# 64-bit Windows program of our own that starts and ends 320 threads, at most 8 at once, then 64 at once, then 40). Each part is said:
# node    strict in Node: what every thread returned, the sum they added to, and the files and lines that every eighth
#         wrote as its last acts (fixtures/threads-end/expected.txt); and, on Linux, the most threads the process had at once:
#         no more than 160 (the 64 and the 40, and Node's own), so the worker of an ended thread goes
# chrome  the same in headless Chrome; the page stored each of the 40 files; and Chrome's own count of the page's
#         workers: more than 424 are started (one for each thread, and the pool that waits for threads), no more than
#         137 live at once (the 40, the 64 before them, whose workers may still be ending, the pool and the main thread), and at the end the pool and the app's main thread (33). The worker of an ended thread that
#         stays is some 15 MB each time. The page opens no BroadcastChannel: every worker would get each message of
#         the others, and one that is blocked in the app's code keeps them (20,000 lines printed: 2.5 GB in the tab).
#         No start is refused: Windows refuses none, though the page has 32 workers ready. Then a page that gives no
#         worker after its 48th (a stand-in for one with no memory left): a start is refused after some 10 s, once, the
#         next five within a second, and the 46 threads that were made all end right (the other two: the app's main thread's, and
#         the one that holds the app's module for the page, web/browser/module.js). And a page whose own thread is
#         busy for 12 s when the first worker is taken: it refuses none of 60 that all stay.
# THREADSEND_PARTS=node,chrome chooses the parts (default both). Environment: MINGW (see build.sh), JOBS, CHROME.
set -uo pipefail
root=$(cd "$(dirname "$0")/.." && pwd); cd "$root"
if ! command -v timeout > /dev/null; then timeout() { local s=${1%s}; shift; perl -e 'alarm shift; exec @ARGV or exit 127' "$s" "$@"; }; fi
d=out/threads-end; mkdir -p $d; parts=${THREADSEND_PARTS:-node,chrome}; want=fixtures/threads-end/expected.txt
fail() { echo "$*"; exit 1; }
fixtures/threads-end/build.sh $d > $d/build.log 2>&1 || fail "fixtures/threads-end did not compile ($d/build.log)"
app=$d/wasm/app.wasm
if [ ! -f $app ] || [ ! $app -nt $d/threads-end.exe ] || [ -n "$(find rt bases/windows-x64 tools/build-app.sh target/release/lifter -newer $app -print 2>/dev/null | head -1)" ]; then
  BASE=windows-x64 tools/build-app.sh $d/threads-end.exe $d/wasm > $d/lift.log 2>&1 || fail "fixtures/threads-end did not build ($d/lift.log)"
fi
# (the threads' own lines in the order of their numbers: up to eight are alive at once)
same() {
  { tr -d '\r' < "$1" | grep -E '^thread [0-9]+$' | sort -k2n; tr -d '\r' < "$1" | grep -E '^(one after|up to|their files|64 at once|40 at once|thread .* not made)'; } > "$1.lines"
  cmp -s "$1.lines" $want || { echo "$1 differs from $want:"; diff "$1.lines" $want | head -6; exit 1; }
}
said=
case ",$parts," in *,node,*)
  SW_STRICT=1 node web/run-node.mjs $app $d/threads-end.exe > $d/node.txt 2>&1 & pid=$!; peak=0; begun=$(date +%s); trap 'kill $pid 2> /dev/null' EXIT
  while kill -0 $pid 2> /dev/null; do
    n=$(sed -n 's/^Threads:[^0-9]*//p' /proc/$pid/status 2> /dev/null); [ "${n:-0}" -gt $peak ] && peak=$n; sleep 0.1
    [ $(( $(date +%s) - begun )) -lt 120 ] || fail "node: did not end in 120 s ($d/node.txt)"
  done
  trap - EXIT; wait $pid || fail "node: did not end well ($d/node.txt)"
  same $d/node.txt; [ $peak -le 160 ] || fail "node: the workers of ended threads stay: the process had $peak threads at once"
  said="node: 424 threads ended, the right sum, 40 files and lines"; [ $peak = 0 ] || said="$said, $peak threads of the process at once at most";; esac
case ",$parts," in *,chrome,*)
  chrome=${CHROME:-}; [ -n "$chrome" ] || { [ "$(uname)" = Darwin ] && chrome="/Applications/Google Chrome.app/Contents/MacOS/Google Chrome" || chrome=google-chrome; }
  if [ ! -x "$chrome" ] && ! command -v "$chrome" > /dev/null; then said="$said${said:+; }chrome: skipped (no $chrome)"
  else
    CHROME=$chrome WORKERS=1 SW_STRICT=1 INIT_SCRIPT='const B = BroadcastChannel; globalThis.BroadcastChannel = class extends B { constructor(n) { super(n); console.log(`a BroadcastChannel was opened: ${n}`); } };' TIMEOUT=180 timeout 240 node tools/run-chrome.mjs $app $d/threads-end.exe > $d/chrome.txt 2>&1 || fail "chrome: did not end well ($d/chrome.txt)"
    same $d/chrome.txt
    grep '^a BroadcastChannel was opened' $d/chrome.txt && fail "chrome: the workers' messages go to every worker ($d/chrome.txt)"
    grep '^page exception' $d/chrome.txt && fail "chrome: an exception in the page ($d/chrome.txt)"
    stored=$(grep -oE '^storage: saved .*threads-end/[0-9]+\.txt' $d/chrome.txt | sort -u | wc -l | tr -d ' ')
    [ "$stored" = 40 ] || fail "chrome: the page stored $stored of the 40 files ($d/chrome.txt)"
    read -r started most now < <(sed -n 's/^workers: \([0-9]*\) started, \([0-9]*\) at once at most, \([0-9]*\) at the end$/\1 \2 \3/p' $d/chrome.txt)
    [ "${started:-0}" -gt 424 ] || fail "chrome: ${started:-no} workers counted for 424 threads ($d/chrome.txt)"
    [ "$most" -le 137 ] && [ "$now" -le 34 ] || fail "chrome: the workers of ended threads stay: $started started, $most at once at most, $now at the end (the pool and the main thread are 33)"
    CHROME=$chrome SW_STRICT=1 INIT_SCRIPT='if (globalThis.window) { const W = Worker; let n = 0; globalThis.Worker = function (...a) { return ++n > 48 ? { postMessage() {}, terminate() {} } : new W(...a); }; }' TIMEOUT=60 timeout 90 node tools/run-chrome.mjs $app $d/threads-end.exe most 200 > $d/most.txt 2>&1 || fail "chrome: a page with 48 workers: did not end well ($d/most.txt)"
    read -r made right first again next < <(tr -d '\r' < $d/most.txt | sed -n 's/^most: \([0-9]*\) made, \([0-9]*\) right; the first refused after \([0-9]*\) ms; of five more \([0-9]*\) made, in \([0-9]*\) ms$/\1 \2 \3 \4 \5/p')
    [ "${made:-0}" = 46 ] && [ "$right" = 46 ] && [ "$again" = 0 ] || fail "chrome: a page with 48 workers: $(grep '^most' $d/most.txt || echo no answer) ($d/most.txt)"
    [ "$first" -ge 9000 ] && [ "$first" -le 20000 ] && [ "$next" -le 1000 ] || fail "chrome: a page with 48 workers: the first refusal took $first ms (some 10,000), five more $next (at most 1,000)"
    CHROME=$chrome SW_STRICT=1 INIT_SCRIPT='if (globalThis.window) { const W = Worker; let n = 0; globalThis.Worker = function (...a) { if (++n === 34) for (const t = performance.now(); performance.now() - t < 12000;); return new W(...a); }; }' TIMEOUT=90 timeout 120 node tools/run-chrome.mjs $app $d/threads-end.exe most 60 > $d/busy.txt 2>&1 || fail "chrome: a page busy for 12 s: did not end well ($d/busy.txt)"
    grep -q '^most: 60 made, 60 right' $d/busy.txt || fail "chrome: a page busy for 12 s: $(grep '^most' $d/busy.txt || echo no answer) ($d/busy.txt)"
    said="$said${said:+; }chrome: the same, stored by the page; $started workers started, $most at once at most, $now at the end; with no more workers to come refused after $first ms, five more in $next; none by a page busy for 12 s"
  fi;; esac
echo "$said"
