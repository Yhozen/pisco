#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/run.sh rawinput: fixtures/rawinput (raw input as ezEngine reads it, a 64-bit and a 32-bit Windows program) built with
# llvm-mingw, lifted and run in Node in strict mode on the virtual clock, playing fixtures/rawinput/sessions/keys.json.
# What it prints must be fixtures/rawinput/expected.txt, twice: each key and mouse event as WM_INPUT (RAWINPUT's
# 64-bit layout, the scan code and RI_KEY_E0 of an extended key) and as the legacy message after it, with the
# WM_CHAR or WM_SYSCHAR TranslateMessage makes of a key going down, until it asks for keys without legacy messages
# and no raw mouse. expected.txt was written from the Win32 documentation and
# checked by hand, not made by Wine: Wine's input under the oracle's player is not paced by frames, so its motions
# split differently. The 32-bit program's lines (expected32.txt) differ in two things alone. The sizes: its handles
# and WPARAM are 4 bytes, so RAWINPUTHEADER is 16 bytes, a key's RAWINPUT 32, the mouse's 40, a RAWINPUTDEVICE 12.
# And the mouse's place: windows-x86 starts the cursor in the middle of its screen of 1024x768, and a window has a
# frame (3 and 29 pixels before its client area); windows-x64 starts it in the middle of the window.
set -uo pipefail
root=$(cd "$(dirname "$0")/.." && pwd); cd "$root"
d=out/rawinput; mkdir -p $d
fail() { echo "$*"; exit 1; }
fixtures/rawinput/build.sh $d > $d/build.log 2>&1 || fail "fixtures/rawinput did not compile ($d/build.log)"
BASE=windows-x64 tools/build-app.sh $d/rawinput.exe $d/wasm > $d/lift.log 2>&1 || fail "fixtures/rawinput did not build ($d/lift.log)"
BASE=windows-x86 tools/build-app.sh $d/rawinput32.exe $d/wasm32 > $d/lift32.log 2>&1 || fail "fixtures/rawinput did not build as a 32-bit program ($d/lift32.log)"
run() { # name, module folder, program, expected
  SW_SESSION=fixtures/rawinput/sessions/keys.json SW_STRICT=1 SW_CLOCK=16667 timeout 120 node web/run-node.mjs $d/$2/app.wasm $d/$3.exe > $d/$1.log 2>&1 \
    || fail "fixtures/rawinput did not end with the session ($d/$1.log)"
  grep -q '^pisco: session done' $d/$1.log || fail "the session did not end ($d/$1.log)"
  grep -v '^pisco: ' $d/$1.log > $d/$1.txt
  cmp -s $d/$1.txt $4 || { echo "$1: differs from $4 (< ours, > expected):"; diff $d/$1.txt $4 | head -12; exit 1; }
}
run got wasm rawinput fixtures/rawinput/expected.txt; run got2 wasm rawinput fixtures/rawinput/expected.txt; run got32 wasm32 rawinput32 fixtures/rawinput/expected32.txt
echo "$(grep -c '^WM_INPUT' fixtures/rawinput/expected.txt) WM_INPUT and $(grep -c '^WM_[A-Z]*\(KEY\|MOUSE\|BUTTON\)' fixtures/rawinput/expected.txt) legacy messages and $(grep -c '^WM_\(SYS\)\?CHAR' fixtures/rawinput/expected.txt) characters as expected, twice, and once as a 32-bit program"
