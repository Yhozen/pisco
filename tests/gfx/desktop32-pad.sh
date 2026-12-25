#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/gfx/desktop32-pad.sh: a gamepad that comes and goes while a 32-bit program runs, in headless Chrome, strict:
# fixtures/desktop32 with the argument "pad", in a page whose navigator.getGamepads has a stand-in from one second after
# the runtime first looks to three seconds after (A, the d-pad's up, the left stick to the right, the right trigger). The
# window that asked for HID devices must be told once of each, the one that asked for disks of nothing, and XInput 1.3
# must read the gamepad while it is there: fixtures/desktop32/expected-pad.txt. The program is the one tests/run.sh
# desktop32 has built in out/desktop32. Environment: CHROME.
set -uo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd); cd "$root"; d=out/desktop32
chrome=${CHROME:-}; [ -n "$chrome" ] || { [ "$(uname)" = Darwin ] && chrome="/Applications/Google Chrome.app/Contents/MacOS/Google Chrome" || chrome=google-chrome; }
if [ ! -x "$chrome" ] && ! command -v "$chrome" > /dev/null; then echo "the gamepad not run (no $chrome)"; exit 0; fi
pad='let first = 0; const button = (v) => ({ pressed: v > 0.5, value: v });
navigator.getGamepads = () => { const now = performance.now(); first ||= now; const t = now - first;
  return t < 1000 || t > 3000 ? [null] : [{ connected: true, id: "stand-in", mapping: "standard", index: 0, timestamp: now,
    buttons: Array.from({ length: 17 }, (_, i) => button(i === 0 || i === 7 || i === 12 ? 1 : 0)), axes: [1, 0, 0, 0] }]; };'
CHROME="$chrome" INIT_SCRIPT="$pad" SW_STRICT=1 TIMEOUT=60 timeout 80 node tools/run-chrome.mjs $d/wasm/app.wasm $d/desktop32.exe pad > $d/pad.txt 2>&1; rc=$?
[ $rc = 0 ] || { echo "the gamepad: exit $rc ($d/pad.txt)"; tail -4 $d/pad.txt | cut -c1-300; exit 1; }
tr -d '\r' < $d/pad.txt | grep -E '^(before: XInput|waiting$|a gamepad came:|it went:|given up:)' > $d/pad-lines.txt
if cmp -s $d/pad-lines.txt fixtures/desktop32/expected-pad.txt; then echo "a gamepad that comes and goes in Chrome: told of each once, read through XInput 1.3 between"
else echo "the gamepad: differs from fixtures/desktop32/expected-pad.txt (< ours, > expected; $d/pad.txt):"; diff $d/pad-lines.txt fixtures/desktop32/expected-pad.txt; exit 1; fi
