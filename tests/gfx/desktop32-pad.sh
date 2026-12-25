#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/gfx/desktop32-pad.sh: a gamepad that comes and goes twice while a 32-bit program runs, in headless Chrome, strict:
# fixtures/desktop32 with the argument "pad", in a page whose navigator.getGamepads has a stand-in from 1.5 to 3 and from
# 4.5 to 6 seconds after the runtime first looks (A, the d-pad's up, the left stick to the right, the right trigger). Two
# windows asked for HID devices: each must be told once when it comes and once when it goes, a full queue only delays it,
# and a window that the full queue kept from hearing of a change that is over by then hears nothing. A window that asked
# for disks hears nothing. XInput 1.3 must read the gamepad while it is there: fixtures/desktop32/expected-pad.txt. The
# program is the one tests/run.sh desktop32 has built in out/desktop32. Environment: CHROME.
set -uo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd); cd "$root"; d=out/desktop32
chrome=${CHROME:-}; [ -n "$chrome" ] || { [ "$(uname)" = Darwin ] && chrome="/Applications/Google Chrome.app/Contents/MacOS/Google Chrome" || chrome=google-chrome; }
if [ ! -x "$chrome" ] && ! command -v "$chrome" > /dev/null; then echo "the gamepad not run (no $chrome)"; exit 0; fi
pad='let first = 0; const button = (v) => ({ pressed: v > 0.5, value: v });
navigator.getGamepads = () => { const now = performance.now(); first ||= now; const t = now - first;
  return t < 1500 || (t > 3000 && t < 4500) || t > 6000 ? [null] : [{ connected: true, id: "stand-in", mapping: "standard", index: 0, timestamp: now,
    buttons: Array.from({ length: 17 }, (_, i) => button(i === 0 || i === 7 || i === 12 ? 1 : 0)), axes: [1, 0, 0, 0] }]; };'
CHROME="$chrome" INIT_SCRIPT="$pad" SW_STRICT=1 TIMEOUT=60 timeout 80 node tools/run-chrome.mjs $d/wasm/app.wasm $d/desktop32.exe pad > $d/pad.txt 2>&1; rc=$?
[ $rc = 0 ] || { echo "the gamepad: exit $rc ($d/pad.txt)"; tail -4 $d/pad.txt | cut -c1-300; exit 1; }
tr -d '\r' < $d/pad.txt | grep -E '^(the queue is full:|a gamepad:|its headset:|messages past|it came:|it went|the window that asked late:|given up:)' > $d/pad-lines.txt
if cmp -s $d/pad-lines.txt fixtures/desktop32/expected-pad.txt; then echo "a gamepad that comes and goes in Chrome: two windows told once of each change, also with the queue full; read through XInput 1.3 between"
else echo "the gamepad: differs from fixtures/desktop32/expected-pad.txt (< ours, > expected; $d/pad.txt):"; diff $d/pad-lines.txt fixtures/desktop32/expected-pad.txt; exit 1; fi
