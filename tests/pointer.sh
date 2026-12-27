#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/pointer.sh: when the page draws the mouse pointer for a 32-bit Windows program, on fixtures/pointer (a program of
# our own), lifted and run strict in Node: with a cursor set, ShowCursor's count not below 0 and the cursor over the
# window in front, and only then. The runtime says each change in its log (SW_TRACE=1).
# Environment: MINGW (llvm-mingw's folder), JOBS (compiles, default 2).
set -uo pipefail
root=$(cd "$(dirname "$0")/.." && pwd); cd "$root"
if ! command -v timeout > /dev/null; then timeout() { local s=${1%s}; shift; perl -e 'alarm shift; exec @ARGV or exit 127' "$s" "$@"; }; fi
MINGW=${MINGW:-$HOME/tools/llvm-mingw-20261117-ucrt-ubuntu-22.04-x86_64}; d=out/pointer; mkdir -p $d
"$MINGW/bin/i686-w64-mingw32-clang" -O2 -Wall -Wextra fixtures/pointer/pointer.c -o $d/pointer.exe -luser32 > $d/build.log 2>&1 || { tail -5 $d/build.log; echo "FAIL: fixtures/pointer did not compile ($d/build.log)"; exit 1; }
JOBS=${JOBS:-2} BASE=windows-x86 tools/build-app.sh $d/pointer.exe $d/app > $d/lift.log 2>&1 || { tail -5 $d/lift.log; echo "FAIL: pointer.exe did not build ($d/lift.log)"; exit 1; }
SW_STRICT=1 SW_TRACE=1 timeout 60 node web/run-node.mjs $d/app/app.wasm $d/pointer.exe > $d/out.txt 2> $d/log.txt; rc=$?
want='before the first cursor: none 1; ShowCursor -1, then 0; the cursor at 20,30; before none: the arrow 1; before the cross: none 1'
[ $rc = 0 ] && [ "$(tr -d '\r' < $d/out.txt)" = "$want" ] || { echo "FAIL: exit $rc: $(tail -1 $d/out.txt | cut -c1-300) ($d/log.txt)"; exit 1; }
# a change is said as it is made, so before the line of the step that made it
tr -d '\r' < $d/log.txt | grep -oE 'the pointer is (not )?drawn|step: .*' > $d/said.txt
diff $d/said.txt - > $d/diff.txt <<'LIST' || { echo "FAIL: the pointer is not drawn as it should be (< ours, > expected):"; head -12 $d/diff.txt; exit 1; }
step: a window, no cursor set yet
the pointer is drawn
step: SetCursor of the arrow
the pointer is not drawn
step: ShowCursor(FALSE)
the pointer is drawn
step: ShowCursor(TRUE)
the pointer is not drawn
step: SetCursorPos outside the window
the pointer is drawn
step: SetCursorPos inside again
the pointer is not drawn
step: SetCursor of none
the pointer is drawn
step: SetCursor of the cross
the pointer is not drawn
step: the window destroyed
LIST
echo "the pointer is drawn with a cursor set, shown and over the window in front, and at no other time (9 steps)"
