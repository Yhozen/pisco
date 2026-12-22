#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/run.sh soundreturn: the browser's Back, then Forward, while an app plays. Chrome keeps the page and the app goes
# on, but Chrome 159 then runs a sound context that has a worklet at half its speed; web/browser/main.js opens a new one.
# The same after a tab in the background was stopped and woken.
# fixtures/winaudio (`winaudio stream 40`) plays in headless Chrome; the page goes to another one for 3 seconds and comes
# back; later it is stopped for 3 seconds where it is. A script in the page says each half second how far its newest context went in it. After each it must
# go at full speed again, on one context, with the ring's read position moving with it and the volume set before. Skipped without Chrome or
# llvm-mingw, and when Chrome did not keep the page (it may: little memory, say). Environment: CHROME, MINGW.
set -uo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd); cd "$root"
chrome=${CHROME:-}; [ -n "$chrome" ] || { [ "$(uname)" = Darwin ] && chrome="/Applications/Google Chrome.app/Contents/MacOS/Google Chrome" || chrome=google-chrome; }
if [ ! -x "$chrome" ] && ! command -v "$chrome" > /dev/null; then echo "skipped: no $chrome"; exit 0; fi
d=out/sound-return; mkdir -p $d; fail() { echo "$*"; exit 1; }
fixtures/winaudio/build.sh $d > $d/build.log 2>&1 || fail "fixtures/winaudio did not compile ($d/build.log)"
BASE=windows-x86 tools/build-app.sh $d/winaudio.exe $d/wasm > $d/lift.log 2>&1 || fail "fixtures/winaudio did not build ($d/lift.log)"
cat > $d/init.js <<'J'
(() => {
  const all = [], Context = AudioContext, Node = AudioWorkletNode; let u32 = null, last = null, back = '';
  globalThis.AudioContext = class extends Context { constructor(...a) { super(...a); all.push(this); } createGain() { return this.gain = super.createGain(); } };
  globalThis.AudioWorkletNode = class extends Node { constructor(...a) { super(...a); const post = this.port.postMessage.bind(this.port); this.port.postMessage = (m) => { u32 = new Uint32Array(m.buffer, m.addr, 16); post(m); }; } };
  addEventListener('pageshow', (e) => { if (e.persisted) { back = 'back '; last = null; console.log('sound: the page is back'); } });
  document.addEventListener('resume', () => { if (back) { back = 'woken '; last = null; } });   // (at the return it comes before pageshow)
  setInterval(() => { const c = all.at(-1); if (!c || !u32) return;
    const now = { c, t: performance.now(), at: c.currentTime, read: Atomics.load(u32, 1) };
    if (last?.c === c) console.log(`sound: ${back}rate ${((now.at - last.at) * 1000 / (now.t - last.t)).toFixed(2)} read ${((now.read - last.read) / 48 / (now.t - last.t)).toFixed(2)} contexts ${all.filter((x) => x.state === 'running').length} volume ${c.gain?.gain.value}`);
    last = now; }, 500);
})();
J
input='[[1,"Runtime.evaluate",{"expression":"postMessage({ player: 1, type: \"volume\", volume: 0.25 }, \"*\")"}],[4,"Runtime.evaluate",{"expression":"location.href = \"audio-worklet.js\""}],[7,"Runtime.evaluate",{"expression":"history.back()"}],[14,"Page.setWebLifecycleState",{"state":"frozen"}],[17,"Page.setWebLifecycleState",{"state":"active"}]]'
CHROME=$chrome TIMEOUT=60 DURATION=26 INIT_SCRIPT=$(cat $d/init.js) INPUT_AFTER='^.*sound: rate' INPUT=$input node tools/run-chrome.mjs $d/wasm/app.wasm $d/winaudio.exe stream 40 > $d/got.txt 2>&1 || fail "run-chrome: exit $? ($d/got.txt)"
grep -q 'sound: rate' $d/got.txt || fail "the page made no sound ($d/got.txt)"
grep -q 'sound: the page is back' $d/got.txt || { echo "skipped: Chrome did not keep the page"; exit 0; }
# the median of the half seconds, the first two left out (Chrome says a page's earlier lines again when it comes back: they count twice)
middle() { sed -n "s/.*sound: $1rate \([0-9.-]*\) read \([0-9.-]*\) contexts \([0-9]*\) volume \([0-9.]*\).*/\\$2/p" $d/got.txt | tail -n +3 | sort -n | awk '{ v[NR] = $1 } END { print NR ? v[int((NR + 1) / 2)] : "none" }'; }
said="before: rate $(middle '' 1), the ring read at $(middle '' 2); after the return: rate $(middle 'back ' 1), the ring read at $(middle 'back ' 2), $(middle 'back ' 3) context running, volume $(middle 'back ' 4); after a stop: rate $(middle 'woken ' 1), $(middle 'woken ' 2), $(middle 'woken ' 3), $(middle 'woken ' 4)"
for way in 'back ' 'woken '; do awk -v r="$(middle "$way" 1)" -v q="$(middle "$way" 2)" -v c="$(middle "$way" 3)" -v v="$(middle "$way" 4)" 'BEGIN { exit !(r > 0.9 && r < 1.1 && q > 0.9 && q < 1.1 && c == 1 && v == 0.25) }' || fail "$said ($d/got.txt)"; done
echo "$said"
