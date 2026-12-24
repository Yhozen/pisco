#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/threads-end.sh: what a guest thread held goes with it, and what it did last is kept, on fixtures/threads-end (a
# 64-bit Windows program of our own that starts and ends 320 threads, at most 8 at once, then 64 at once). Each part is said:
# node    strict in Node: what every thread returned, the sum they added to, and the files and lines that every eighth
#         wrote as its last acts (fixtures/threads-end/expected.txt)
# chrome  the same in headless Chrome; the page stored each of the 40 files; and Chrome's own count of the page's
#         workers: more than 384 are started (one for each thread, and the pool that waits for threads), no more than
#         97 live at once (the 64, the pool and the main thread), and at the end the pool and the app's main thread (33). The worker of an ended thread that
#         stays is some 15 MB each time. The page opens no BroadcastChannel: every worker would get each message of
#         the others, and one that is blocked in the app's code keeps them (20,000 lines printed: 2.5 GB in the tab).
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
  { tr -d '\r' < "$1" | grep -E '^thread [0-9]+$' | sort -k2n; tr -d '\r' < "$1" | grep -E '^(one after|up to|their files|64 at once|thread .* not made)'; } > "$1.lines"
  cmp -s "$1.lines" $want || { echo "$1 differs from $want:"; diff "$1.lines" $want | head -6; exit 1; }
}
said=
case ",$parts," in *,node,*)
  SW_STRICT=1 timeout 120 node web/run-node.mjs $app $d/threads-end.exe > $d/node.txt 2>&1 || fail "node: did not end well ($d/node.txt)"
  same $d/node.txt; said="node: 384 threads ended, the right sum, 40 files and lines";; esac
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
    [ "${started:-0}" -gt 384 ] || fail "chrome: ${started:-no} workers counted for 384 threads ($d/chrome.txt)"
    [ "$most" -le 97 ] && [ "$now" -le 34 ] || fail "chrome: the workers of ended threads stay: $started started, $most at once at most, $now at the end (the pool and the main thread are 33)"
    said="$said${said:+; }chrome: the same, stored by the page; $started workers started, $most at once at most, $now at the end"
  fi;; esac
echo "$said"
