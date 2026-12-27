#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/pointer.sh: when and where the page draws the mouse pointer for a 32-bit Windows program, on fixtures/pointer (a program
# of our own), lifted and run strict in Node on the virtual clock, with four motions of the mouse
# (fixtures/pointer/sessions/motion.json). The runtime says in its log (SW_TRACE=2) what it tells the page: the pointer at
# its place in the window in front, or none.
# Environment: MINGW (llvm-mingw's folder), JOBS (compiles, default 2).
set -uo pipefail
root=$(cd "$(dirname "$0")/.." && pwd); cd "$root"
if ! command -v timeout > /dev/null; then timeout() { local s=${1%s}; shift; perl -e 'alarm shift; exec @ARGV or exit 127' "$s" "$@"; }; fi
MINGW=${MINGW:-$HOME/tools/llvm-mingw-20261117-ucrt-ubuntu-22.04-x86_64}; d=out/pointer; mkdir -p $d
"$MINGW/bin/i686-w64-mingw32-clang" -O2 -Wall -Wextra fixtures/pointer/pointer.c -o $d/pointer.exe -ld3d11 -luser32 -lgdi32 > $d/build.log 2>&1 || { tail -5 $d/build.log; echo "FAIL: fixtures/pointer did not compile ($d/build.log)"; exit 1; }
JOBS=${JOBS:-2} BASE=windows-x86 tools/build-app.sh $d/pointer.exe $d/app > $d/lift.log 2>&1 || { tail -5 $d/lift.log; echo "FAIL: pointer.exe did not build ($d/lift.log)"; exit 1; }
SW_STRICT=1 SW_TRACE=2 SW_CLOCK=16667 SW_SESSION=fixtures/pointer/sessions/motion.json timeout 60 node web/run-node.mjs $d/app/app.wasm $d/pointer.exe > $d/out.txt 2> $d/log.txt; rc=$?
want='destroyed 2; a destroyed one is refused 1, error 1402, and the cross stays 1
before the first cursor: none 1; ShowCursor -1, then 0; the cursor at 20,30; before none: the arrow 1; before the cross: none 1
asked for the cursor 3 times, 0 wrong, 0 with the mouse captured; the rectangle that held it 1; then the screen'\''s 1
asked for its own motion 0 times; the mode set 1; then the cursor'\''s rectangle 0,0 640x480'
[ $rc = 0 ] && [ "$(tr -d '\r' < $d/out.txt | grep -v '^pisco: ')" = "$want" ] || { echo "FAIL: exit $rc: $(grep -v '^pisco: ' $d/out.txt | tail -2 | cut -c1-300) ($d/log.txt)"; exit 1; }
# a change is said as it is made, so before the line of the step that made it
tr -d '\r' < $d/log.txt | grep -oE 'the pointer is (not drawn|drawn at [0-9]+,[0-9]+)|step: .*' > $d/said.txt
diff $d/said.txt - > $d/diff.txt <<'LIST' || { echo "FAIL: the pointer is not drawn as it should be (< ours, > expected):"; head -12 $d/diff.txt; exit 1; }
step: a window, no cursor set yet
the pointer is drawn at 100,110
step: SetCursor of the arrow
the pointer is not drawn
step: ShowCursor(FALSE)
the pointer is drawn at 100,110
step: ShowCursor(TRUE)
the pointer is not drawn
step: SetCursorPos outside the window
the pointer is drawn at 20,30
step: SetCursorPos inside again
the pointer is not drawn
step: SetCursor of none
the pointer is drawn at 20,30
step: SetCursor of the cross
the pointer is not drawn
step: a blank cursor made of a mask and colours
the pointer is drawn at 20,30
the pointer is not drawn
step: one whose mask has a lower half beside the colours
the pointer is drawn at 20,30
step: one with a pixel in it
the pointer is not drawn
step: a blank cursor made of a mask alone
the pointer is drawn at 20,30
step: one with a pixel in it, of a mask alone
the pointer is not drawn
step: a blank one of CreateCursor's
step: destroyed while it is set
the pointer is drawn at 20,30
step: SetCursor of the cross again
step: SetCursor of the destroyed one
the pointer is not drawn
step: a blank one of a mask and colours again
the pointer is drawn at 20,30
step: destroyed, the cross set, and the destroyed one
the pointer is not drawn
step: the window destroyed, before any message is read
the pointer is drawn at 100,90
step: a window with a frame, the cursor at 100,90 of its client area
the pointer is drawn at 130,100
step: moved by 30,10
the pointer is drawn at 40,50
step: moved far up and left, held at 40,50
the pointer is drawn at 45,55
the pointer is not drawn
step: moved, and hidden as Windows asked
the pointer is drawn at 45,55
step: the arrow again, the mouse captured
the pointer is drawn at 46,57
step: moved with the mouse captured, and not asked
step: a motion the program posts itself
step: another display mode
LIST
echo "the pointer is drawn where it should be, and at no other time ($(grep -c '^step:' $d/said.txt) steps): SetCursor, ShowCursor, SetCursorPos, ClipCursor, blank cursors, destroyed ones, a window with a frame, four motions, WM_SETCURSOR, a captured mouse, a motion of the program's own, another display mode"
