#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/gfx/d3d9-window.sh: a window, the display's mode and the mouse around a full-screen Direct3D 9 device and
# DirectInput's exclusive mouse (rt/windows-x86/user32.c, d3d9.c, dinput8.c), on fixtures/d3d9's window.c: a 32-bit
# program of our own that prints a line for each thing it looks at.
# frame  the window CreateWindowEx makes from AdjustWindowRect's rectangle has the client area asked, for a
#        captioned style, a popup, and a popup with a border or a dialog frame alone
# style  a style written while the window is full screen leaves its client area the mode's, and is the window's frame
#        once the device is reset to a window
# mode   the display's mode is the desktop's again once a full-screen device is released, and once a window is
#        destroyed in full screen; a full-screen device made again on the window has its mode, a windowed one finds
#        the window as it was before full screen
# released  a window whose full-screen device was released: a style written then is its frame at once, so the
#        window the app places for a client area has that client area, says it in WM_SIZE, and keeps it under a
#        windowed device made with a back buffer of that size; the display's mode is no longer that window's to put
#        back: destroying it leaves the mode of a second window's full-screen device, and a mode the app set with
#        ChangeDisplaySettings since stays through a full-screen device made on it again and released, a windowed
#        one, and the window's destruction
# mouse  the window gets no mouse messages while DirectInput holds the mouse exclusively, and gets them again once
#        that device is released, also when it was not unacquired first
# No game file: fixtures/d3d9/build.sh builds it, tools/build-app.sh lifts it, and it runs strict in Node with the
# null GPU on a virtual clock, with fixtures/d3d9/sessions/d3d9window.json moving the mouse. Its lines must be
# fixtures/d3d9/expected-window.txt.
# Environment: MINGW (see fixtures/d3d9/build.sh), JOBS (compiles, default 2).
set -uo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd); cd "$root"
if ! command -v timeout > /dev/null; then timeout() { local s=${1%s}; shift; perl -e 'alarm shift; exec @ARGV or exit 127' "$s" "$@"; }; fi
d=out/d3d9; f=fixtures/d3d9; exe=$d/d3d9window.exe; w=$d/window/app.wasm; o=$d/window.txt
mkdir -p $d
$f/build.sh $d > $d.fixture.log 2>&1 || { tail -5 $d.fixture.log; echo "the fixture did not build ($d.fixture.log)"; echo FAIL; exit 1; }
if [ ! -f $w ] || [ ! $w -nt $exe ] || [ -n "$(find rt bases/windows-x86 tools/build-app.sh target/release/lifter target/release/pisco -newer $w -print 2>/dev/null | head -1)" ]; then
  env JOBS=${JOBS:-2} tools/build-app.sh $exe $d/window > $d/window.build.log 2>&1 || { tail -5 $d/window.build.log; echo "d3d9window.exe did not lift or compile ($d/window.build.log)"; echo FAIL; exit 1; }
fi
SW_SESSION=$f/sessions/d3d9window.json SW_STRICT=1 SW_CLOCK=16667 timeout 120 node web/run-node.mjs $w $exe > $o 2>&1; rc=$?
grep '^d3d9window: ' $o | tr -d '\r' > $d/window.lines.txt
if [ $rc != 0 ]; then echo "exit $rc: $o"; tail -3 $o; echo FAIL; exit 1; fi
if ! grep -q '^d3d9window: done' $o; then echo "it did not come to its end: $o"; tail -3 $o; echo FAIL; exit 1; fi
if ! cmp -s $d/window.lines.txt $f/expected-window.txt; then
  echo "differs from $f/expected-window.txt (< ours, > expected):"; diff $d/window.lines.txt $f/expected-window.txt | head -12; echo FAIL; exit 1
fi
part() { grep -c "^d3d9window: $1: " $f/expected-window.txt; }
echo "$(wc -l < $f/expected-window.txt | tr -d ' ') lines as expected: $(part frame) of a window's frame, $(part style) of a style written in full screen, $(part mode) of the display's mode, $(part released) of a window its full-screen device left, $(part mouse) of the mouse"
echo PASS
