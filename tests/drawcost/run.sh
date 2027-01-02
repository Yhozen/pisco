#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/drawcost/run.sh: what the page's back end (web/gpu/backend.js) does for each draw, measured in Node without a
# GPU: three programs of our own (fixtures/d3d11-many: record64, a frame with a game's counts, 2,353 draws; pools32, 3,072
# draws a frame; many64, 365) run in Node and captured (SW_GPU_CAPTURE), then each capture drawn again by the page's back
# end over a device that only counts and notes (tests/drawcost/replay.mjs). Each said as PASS or FAIL:
#   same      drawn twice, in two processes: the same calls to the device, in the same order, with the same arguments
#             (a hash of all of them), every frame's draws, no WebGPU error. A capture is made new each time, and two are
#             not the same (a program's threads), so two runs of this step have other hashes. A change to the back end
#             that is to change none of its calls is checked on one capture: node tests/drawcost/replay.mjs
#             out/drawcost/record --noted before it and after it
#   frozen    the same capture drawn by the back end of an older commit, whose name is in tests/drawcost/frozen, and by this
#             tree's, in turn: as many draws, nothing asked of the device more often, no more bytes, not 1.3 times as long a frame, with
#             some room for what is a matter of time (tests/drawcost/against.mjs)
# And the back end's time a frame and a draw, the median of the last 20 frames of three rounds, with how many of the
# bindings were found as a draw before found them (not checked: a machine's load moves the times).
# Environment: MINGW (see fixtures/d3d11-many/build.sh), JOBS (compiles, default 2).
set -uo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd); cd "$root"
if ! command -v timeout > /dev/null; then timeout() { local s=${1%s}; shift; perl -e 'alarm shift; exec @ARGV or exit 127' "$s" "$@"; }; fi
d=out/d3d11-many; o=out/drawcost; fail=0
mkdir -p $d $o
result() { printf '%-6s %-10s %s%s\n' "$1" "$2" "$3" "${4:+ ($4)}"; [ "$3" = PASS ] || fail=1; }
fixtures/d3d11-many/build.sh $d > $o/fixture.log 2>&1 || { tail -5 $o/fixture.log; echo "the fixture did not build ($o/fixture.log)"; echo FAIL; exit 1; }
for a in record64:record:windows-x64:10:40 pools32:pools32:windows-x86:8:20 app64:many64:windows-x64:30:50; do
  IFS=: read -r out exe base from frames <<< "$a"; app=$d/$out/app.wasm
  if [ ! -f $app ] || [ ! $app -nt $d/$exe.exe ] || [ -n "$(find rt bases/$base tools/build-app.sh target/release/lifter -newer $app -print 2>/dev/null | head -1)" ]; then
    env JOBS=${JOBS:-2} BASE=$base tools/build-app.sh $d/$exe.exe $d/$out > $o/build-$out.log 2>&1 || { tail -5 $o/build-$out.log; result "$exe" build FAIL "$o/build-$out.log"; continue; }
  fi
  c=$o/$exe; rm -rf $c
  SW_STRICT=1 SW_CLOCK=16667 SW_GPU_CAPTURE=$c SW_GPU_CAPTURE_FROM=$from SW_GPU_CAPTURE_FRAMES=$((frames - from)) timeout 600 node web/run-node.mjs $app $d/$exe.exe --frames $((frames + 2)) > $c.txt 2>&1
  [ -f $c/gpu.cap ] || { result "$exe" capture FAIL "no capture: $c.txt"; continue; }
  timeout 600 node tests/drawcost/replay.mjs $c --noted > $c-1.json 2> $c-1.err && timeout 600 node tests/drawcost/replay.mjs $c --noted > $c-2.json 2> $c-2.err \
    || { result "$exe" same FAIL "the replay stopped: $c-1.err, $c-2.err"; continue; }
  timeout 900 node tests/drawcost/replay.mjs $c --rounds 3 > $c-time.json 2> $c-time.err || true
  node -e '
    const fs = require("fs"), [a, b, t, exe] = process.argv.slice(1), [x, y] = [JSON.parse(fs.readFileSync(a)), JSON.parse(fs.readFileSync(b))];
    const say = (what, ok, line) => { console.log(`${exe.padEnd(7)} ${what.padEnd(5)} ${ok ? "PASS" : "FAIL"} (${line})`); if (!ok) process.exitCode = 1; };
    say("same", x.hash === y.hash && x.noted === y.noted && x.draws === y.draws && x.draws > 0 && x.errors === 0 && y.errors === 0,
      `${x.noted} calls, hash ${x.hash}${x.hash === y.hash ? "" : ` and ${y.hash}`}; ${x.draws} draws${x.draws === y.draws ? "" : ` and ${y.draws}`}; WebGPU errors ${x.errors} and ${y.errors}`);
    try {
      const j = JSON.parse(fs.readFileSync(t)), n = j.frames.length / 3, last = [];
      for (let r = 0; r < 3; r++) last.push(...j.frames.slice(r * n + Math.max(0, n - 20), (r + 1) * n)); last.sort((p, q) => p - q);
      const ms = last[last.length >> 1], all = j.again + j.worked;
      console.log(`${exe.padEnd(7)} time  ${ms.toFixed(2)} ms a frame, ${(1000 * ms / (j.draws / n)).toFixed(2)} us a draw (${Math.round(j.draws / n)} draws); ${all ? `${(100 * j.again / all).toFixed(1)} % of the bindings found as a draw before found them` : "no binding worked out by bindGroups"}`);
    } catch (e) { console.log(`${exe.padEnd(7)} time  not measured: ${e.message}`); }
  ' $c-1.json $c-2.json $c-time.json "$exe" || fail=1
  timeout 600 node tests/drawcost/against.mjs $c || fail=1
done
[ $fail = 0 ] && echo PASS || echo FAIL
exit $fail
