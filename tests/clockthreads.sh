#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/run.sh clockthreads: fixtures/clockthreads (threads that sleep while the main thread presents frames, a 64-bit
# Windows program) built with llvm-mingw, lifted and run in Node in strict mode on the virtual clock (SW_CLOCK=16667).
# What it prints must be fixtures/clockthreads/expected.txt, twice: each time it prints is the frames presented times
# 16.667 ms plus what the main thread waited and slept (docs/spec/sessions.md, Time), also beside a wait of 24 days. expected.txt was worked out
# from that rule, not made by Wine: Wine runs on the host's clock.
# Then tests/clock-threads.mjs: the page's clock on the host's time (web/clock.mjs), read by four threads, never goes back.
set -uo pipefail
root=$(cd "$(dirname "$0")/.." && pwd); cd "$root"
d=out/clockthreads; mkdir -p $d
fail() { echo "$*"; exit 1; }
page=$(node tests/clock-threads.mjs) || fail "tests/clock-threads.mjs: $page"
fixtures/clockthreads/build.sh $d > $d/build.log 2>&1 || fail "fixtures/clockthreads did not compile ($d/build.log)"
BASE=windows-x64 tools/build-app.sh $d/clockthreads.exe $d/wasm > $d/lift.log 2>&1 || fail "fixtures/clockthreads did not build ($d/lift.log)"
run() {
  SW_STRICT=1 SW_CLOCK=16667 timeout 120 node web/run-node.mjs $d/wasm/app.wasm $d/clockthreads.exe > $d/$1.log 2>&1 \
    || fail "fixtures/clockthreads did not end ($d/$1.log)"
  grep -v '^pisco: ' $d/$1.log > $d/$1.txt
  cmp -s $d/$1.txt fixtures/clockthreads/expected.txt || { echo "$1: differs from expected.txt (< ours, > expected):"; diff $d/$1.txt fixtures/clockthreads/expected.txt | head -12; exit 1; }
}
run got; run got2
echo "$(grep -c ' ms$' fixtures/clockthreads/expected.txt) times as expected, twice: $(grep '^frame 120' fixtures/clockthreads/expected.txt); none moved to a wait 24 days away; $page"
