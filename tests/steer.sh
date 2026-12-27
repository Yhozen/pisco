#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/run.sh steer: an app that is open in headless Chrome is steered from outside, step by step, and asked where
# it is. fixtures/rawinput (a 64-bit Windows program of our own that prints every input message its window gets) is
# started by tools/run-chrome.mjs with STEER=1, which prints Chrome's DevTools port. Then:
#   tools/steer.mjs  lock, a key tapped, relative mouse motion of 40 by -10 in ten steps, a click, a screenshot of the
#                    page, an expression evaluated. The program must have printed the key going down and up (raw and
#                    legacy), raw mouse motion that adds up to 40 and -10, and the left button down and up; the
#                    screenshot must be a PNG; the expression's value must be printed. A word that is no command must
#                    end it with status 2, and a port where no Chrome is with status 1.
#   tools/where.mjs  one second of samples: it must name at least one worker and its samples.
# Skipped without llvm-mingw or Chrome. Environment: MINGW (fixtures/rawinput/build.sh), CHROME.
set -uo pipefail
root=$(cd "$(dirname "$0")/.." && pwd); cd "$root"
d=out/steer; mkdir -p $d; pid=
fail() { echo "$*"; [ -n "$pid" ] && kill $pid 2>/dev/null; echo FAIL; exit 1; }
chrome=${CHROME:-}; [ -n "$chrome" ] || { [ "$(uname)" = Darwin ] && chrome="/Applications/Google Chrome.app/Contents/MacOS/Google Chrome" || chrome=google-chrome; }
if [ ! -x "$chrome" ] && ! command -v "$chrome" > /dev/null; then echo "skipped: no $chrome"; exit 0; fi
fixtures/rawinput/build.sh $d > $d/build.log 2>&1 || fail "fixtures/rawinput did not compile ($d/build.log)"
BASE=windows-x64 tools/build-app.sh $d/rawinput.exe $d/wasm > $d/lift.log 2>&1 || fail "fixtures/rawinput did not build ($d/lift.log)"
rm -f $d/page.png; : > $d/run.log   # (else the loop can read an earlier run's lines before this one's shell has emptied the file)
CHROME="$chrome" STEER=1 TIMEOUT=150 node tools/run-chrome.mjs $d/wasm/app.wasm $d/rawinput.exe > $d/run.log 2>&1 & pid=$!
for i in $(seq 1 450); do grep -q '^RegisterRawInputDevices: 1' $d/run.log && grep -q '^steer: DevTools port ' $d/run.log && break; kill -0 $pid 2>/dev/null || break; sleep 0.2; done
port=$(sed -n 's/^steer: DevTools port \([0-9][0-9]*\)$/\1/p' $d/run.log | head -1)
[ -n "$port" ] || fail "the runner did not print the DevTools port ($d/run.log)"
grep -q '^RegisterRawInputDevices: 1' $d/run.log || fail "the program did not start in 90 s ($d/run.log)"
sleep 1
node tools/steer.mjs $port "lock ; tap KeyA ; wait 300 ; move 40 -10 200 ; wait 300 ; click ; wait 300 ; snap $d/page ; eval 6 * 7" > $d/steer.txt 2>&1 || fail "tools/steer.mjs failed ($d/steer.txt)"
node tools/where.mjs $port 1 > $d/where.txt 2>&1 || fail "tools/where.mjs failed ($d/where.txt)"
node tools/steer.mjs $port "wait 10 ; jump 3" > $d/steer-bad.txt 2>&1; bad=$?
sleep 1; kill $pid 2>/dev/null; wait $pid 2>/dev/null; pid=
node tools/steer.mjs $port "wait 10" > $d/steer-gone.txt 2>&1; gone=$?
grep -q '^lock: the page holds the pointer$' $d/steer.txt || fail "lock did not say that the page holds the pointer ($d/steer.txt)"
grep -q '^42$' $d/steer.txt || fail "eval did not print 42 ($d/steer.txt)"
[ "$(head -c 8 $d/page.png 2>/dev/null | od -An -tx1 | tr -d ' \n')" = 89504e470d0a1a0a ] || fail "snap wrote no PNG at $d/page.png"
grep -q 'key MakeCode 0x1e Flags 0x0 VKey 0x41' $d/run.log && grep -q '^WM_KEYDOWN: vk 0x41 ' $d/run.log || fail "the program did not get the key going down ($d/run.log)"
grep -q 'key MakeCode 0x1e Flags 0x1 VKey 0x41' $d/run.log && grep -q '^WM_KEYUP: vk 0x41 ' $d/run.log || fail "the program did not get the key coming up ($d/run.log)"
moved=$(sed -n 's/.*| mouse .* lLastX \(-\{0,1\}[0-9]*\) lLastY \(-\{0,1\}[0-9]*\).*/\1 \2/p' $d/run.log | awk '{ x += $1; y += $2 } END { print x + 0, y + 0 }')
[ "$moved" = "40 -10" ] || fail "the raw mouse motion adds up to $moved, not 40 -10 ($d/run.log)"
grep -q '^WM_LBUTTONDOWN: ' $d/run.log && grep -q '^WM_LBUTTONUP: ' $d/run.log || fail "the program did not get the left button down and up ($d/run.log)"
[ $bad = 2 ] && grep -q '^steer: not a command: jump 3$' $d/steer-bad.txt || fail "a word that is no command: status $bad, not 2 ($d/steer-bad.txt)"
[ $gone = 1 ] && grep -q '^steer: no Chrome answers on DevTools port ' $d/steer-gone.txt || fail "with Chrome gone: status $gone, not 1 ($d/steer-gone.txt)"
workers=$(sed -n 's/^\([0-9][0-9]*\) workers, sampled for 1 s$/\1/p' $d/where.txt)
[ "${workers:-0}" -ge 1 ] && grep -q '^worker .*: [0-9][0-9]* samples$' $d/where.txt || fail "tools/where.mjs named no worker with samples ($d/where.txt)"
echo "steered: a key, mouse motion of 40 by -10 in $(grep -c '| mouse .* usButtonFlags 0x0 ' $d/run.log) raw messages, a click, a screenshot, an expression; $workers workers sampled"
echo PASS
