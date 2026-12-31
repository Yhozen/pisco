#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/gfx/device-lost.sh: a program whose GPU device is lost while a texture is read back gets an answer that says so,
# and does not wait for ever (docs/spec/host.md, GPU_H_LOST). Four programs of our own (fixtures/device-lost) in headless
# Chrome, first with a page script that ends the device at the second texture read back:
#   map, query, drain  Direct3D 11, waiting in a Map, for an event query, and for all that was sent
#   d3d9, opengl       Direct3D 9 in GetRenderTargetData, OpenGL in glReadPixels and glGetTexImage (opengl64: a 64-bit program, in glReadPixels)
# then, for a Map, Direct3D 9 and OpenGL, with Chrome's GPU process ended while they read again and again (crash: what
# the page waits for then fails, where a device ended by its page has it done).
# The six of the first kind again on the native host (SW_GPU=native, docs/native-host.md), with the device ended by
# tests/gfx/device-lost-native.mjs, where the add-on (tools/build-native-gpu.sh) and a Vulkan driver are; said when not. never: the map is not answered.
# Each prints its lines of fixtures/device-lost/expected.txt, ends with exit 0, and the page has no exception.
# Environment: MINGW (see build.sh), JOBS (compiles, default 2), CHROME, GPU.
set -uo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd); cd "$root"
if ! command -v timeout > /dev/null; then timeout() { local s=${1%s}; shift; perl -e 'alarm shift; exec @ARGV or exit 127' "$s" "$@"; }; fi
d=out/device-lost; fail=0; bad=''; runs=0
ran() { # line, failed: a run's line; the failed ones are said again at the end, where they are seen
  runs=$((runs + 1)); echo "$1"; [ "$2" = 0 ] || { fail=$((fail + 1)); bad+=$1$'\n'; }
}
chrome=${CHROME:-}; [ -n "$chrome" ] || { [ "$(uname)" = Darwin ] && chrome="/Applications/Google Chrome.app/Contents/MacOS/Google Chrome" || chrome=google-chrome; }
if [ ! -x "$chrome" ] && ! command -v "$chrome" > /dev/null; then echo "chrome: skipped (no $chrome)"; echo FAIL; exit 1; fi
mkdir -p $d
fixtures/device-lost/build.sh $d > $d.fixture.log 2>&1 || { tail -5 $d.fixture.log; echo "the fixture did not build ($d.fixture.log)"; echo FAIL; exit 1; }
for w in d3d11:windows-x64 d3d9:windows-x86 opengl:windows-x86 opengl64:windows-x64; do p=${w%%:*}; app=$d/$p/app.wasm
  if [ ! -f $app ] || [ ! $app -nt $d/$p.exe ] || [ -n "$(find rt bases/${w##*:} tools/build-app.sh target/release/lifter -newer $app -print 2>/dev/null | head -1)" ]; then
    env JOBS=${JOBS:-2} BASE=${w##*:} tools/build-app.sh $d/$p.exe $d/$p > $d/build-$p.log 2>&1 || { tail -5 $d/build-$p.log; echo "$p.exe did not lift or compile ($d/build-$p.log)"; echo FAIL; exit 1; }
  fi
done
lose='const ask = GPUAdapter.prototype.requestDevice, copy = GPUCommandEncoder.prototype.copyTextureToBuffer, map = GPUBuffer.prototype.mapAsync; let n = 0, now = false, dev;
GPUAdapter.prototype.requestDevice = async function (d) { return dev = await ask.call(this, d); };
GPUCommandEncoder.prototype.copyTextureToBuffer = function (...a) { if (++n === 2) now = true; return copy.apply(this, a); };
GPUBuffer.prototype.mapAsync = function (...a) { const p = map.apply(this, a); if (now) { now = false; dev.destroy(); } return p; };'
for w in map:d3d11:--map query:d3d11:--query drain:d3d11:--drain d3d9:d3d9: opengl:opengl: opengl64:opengl64: map:d3d11:--map:crash d3d9:d3d9::crash opengl:opengl::crash; do
  IFS=: read -r name p how crash <<< "$w"; o=$d/chrome-$name${crash:+-crash}.txt
  if [ -n "$crash" ]; then way=(INPUT='[[0,"Browser.crashGpuProcess",{}]]' INPUT_AFTER='^lost: before'); else way=(INIT_SCRIPT="$lose"); fi
  env CHROME="$chrome" "${way[@]}" TIMEOUT=60 timeout 90 node tools/run-chrome.mjs $d/$p/app.wasm $d/$p.exe $how > $o 2>&1; rc=$?
  why=""
  if [ $rc != 0 ]; then why="exit $rc"
  elif ! grep -q '^gpu: device lost' $o; then why="the device was not lost"
  elif grep -q '^page exception' $o; then why=$(grep -m1 '^page exception' $o | cut -c1-200)
  elif ! cmp -s <(grep '^lost: ' $o | tr -d '\r') <(sed -n "s/^$name //p" fixtures/device-lost/expected.txt); then why="prints otherwise than fixtures/device-lost/expected.txt"; fi
  if [ -n "$why" ]; then ran "$(printf 'chrome %-13s FAIL (%s: %s)' "$name${crash:+ $crash}" "$why" $o)" 1; else ran "$(printf 'chrome %-13s PASS (told that the device is lost, and it ends)' "$name${crash:+ $crash}")" 0; fi
done
addon=${PISCO_NATIVE_GPU:-target/native-gpu/pisco-native-gpu-$(node -p 'process.platform + "-" + process.arch').node}
if [ ! -f "$addon" ]; then echo "native: skipped (no $addon: tools/build-native-gpu.sh)"
else for w in map:d3d11:--map map:d3d11:--map:never query:d3d11:--query drain:d3d11:--drain d3d9:d3d9: opengl:opengl: opengl64:opengl64:; do
  IFS=: read -r name p how maps <<< "$w"; o=$d/native-$name${maps:+-$maps}.txt
  env LOST_MAPS=$maps SW_GPU=native SW_CLOCK=16667 timeout 60 node --import ./tests/gfx/device-lost-native.mjs web/run-node.mjs $d/$p/app.wasm $d/$p.exe $how > $o 2>&1; rc=$?
  if grep -q 'no GPU found' $o; then echo "native: skipped (no GPU found)"; break; fi
  if grep -q '^test: the add-on is too old' $o; then echo "native: skipped, the add-on is too old ($addon: tools/build-native-gpu.sh)"; break; fi
  why=""
  if [ $rc != 0 ]; then why="exit $rc"
  elif ! grep -q '^test: the device is ended' $o; then why="the device was not ended"
  elif ! cmp -s <(grep '^lost: ' $o | tr -d '\r') <(sed -n "s/^$name //p" fixtures/device-lost/expected.txt); then why="prints otherwise than fixtures/device-lost/expected.txt"; fi
  if [ -n "$why" ]; then ran "$(printf 'native %-13s FAIL (%s: %s)' "$name${maps:+ $maps}" "$why" $o)" 1; else ran "$(printf 'native %-13s PASS (told that the device is lost, and it ends)' "$name${maps:+ $maps}")" 0; fi
done; fi
[ $fail = 0 ] && echo PASS || { printf %s "$bad"; echo "FAIL ($fail of $runs runs)"; exit 1; }
