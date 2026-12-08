#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/run.sh rawinput: fixtures/rawinput (raw input as ezEngine reads it, a 64-bit Windows program) built with
# llvm-mingw, lifted and run in Node in strict mode on the virtual clock, playing fixtures/rawinput/sessions/keys.json.
# What it prints must be fixtures/rawinput/expected.txt, twice: each key and mouse event as WM_INPUT (RAWINPUT's
# 64-bit layout, the scan code and RI_KEY_E0 of an extended key) and as the legacy message after it, with the
# WM_CHAR or WM_SYSCHAR TranslateMessage makes of a key going down, until it asks for keys without legacy messages
# and no raw mouse. expected.txt was written from the Win32 documentation and
# checked by hand, not made by Wine: Wine's input under the oracle's player is not paced by frames, so its motions
# split differently.
set -uo pipefail
root=$(cd "$(dirname "$0")/.." && pwd); cd "$root"
d=out/rawinput; mkdir -p $d
fail() { echo "$*"; exit 1; }
fixtures/rawinput/build.sh $d > $d/build.log 2>&1 || fail "fixtures/rawinput did not compile ($d/build.log)"
BASE=windows-x64 tools/build-app.sh $d/rawinput.exe $d/wasm > $d/lift.log 2>&1 || fail "fixtures/rawinput did not build ($d/lift.log)"
run() {
  SW_SESSION=fixtures/rawinput/sessions/keys.json SW_STRICT=1 SW_CLOCK=16667 timeout 120 node web/run-node.mjs $d/wasm/app.wasm $d/rawinput.exe > $d/$1.log 2>&1 \
    || fail "fixtures/rawinput did not end with the session ($d/$1.log)"
  grep -q '^pisco: session done' $d/$1.log || fail "the session did not end ($d/$1.log)"
  grep -v '^pisco: ' $d/$1.log > $d/$1.txt
  cmp -s $d/$1.txt fixtures/rawinput/expected.txt || { echo "$1: differs from expected.txt (< ours, > expected):"; diff $d/$1.txt fixtures/rawinput/expected.txt | head -12; exit 1; }
}
run got; run got2
echo "$(grep -c '^WM_INPUT' fixtures/rawinput/expected.txt) WM_INPUT and $(grep -c '^WM_[A-Z]*\(KEY\|MOUSE\|BUTTON\)' fixtures/rawinput/expected.txt) legacy messages and $(grep -c '^WM_\(SYS\)\?CHAR' fixtures/rawinput/expected.txt) characters as expected, twice"
