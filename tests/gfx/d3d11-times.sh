#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/gfx/d3d11-times.sh: Direct3D 11's timestamp queries (docs/ezengine.md, "Queries, without waiting"), on
# fixtures/d3d11-times: a program of our own that measures its draws with them as an engine's benchmark does. Lifted on
# base/windows-x64 and windows-x86. Its lines but the measured one are fixtures/d3d11-times/expected.txt, whoever's time
# a timestamp is: none goes back, 800 on their way at once, some let go, one not sent.
# node    strict, in Node: a timestamp is the CPU's time. On the host's clock; and twice on a virtual one, with the same
#         records both times (the times are the host's there too). No record of a timestamp reaches the back end.
# chrome  in headless Chrome (WebGPU), no WebGPU error. Where the device has timestamp-query, the page says how many it
#         answered, and of the measured line: twice the work takes 1.5 to 2.7 times as long, nothing takes at most a tenth
#         of the work's time or 0.5 ms, the program's wait of 100 ms is seen (50 ms at least) and the work after it takes
#         0.4 to 2.5 times what it took before. Then without the feature (the page's without=): the CPU's time, as in Node.
#         Then with the device lost: every timestamp is answered.
# cost    (not by default) in Chrome: what 0, 2 and 20 timestamps a frame cost, on 1,500 frames of 20 passes.
# D3D11TIMES_PARTS=node,chrome chooses the parts. A run where no part ran is a FAIL.
# Environment: MINGW (see build.sh), JOBS (compiles, default 2), CHROME, GPU.
set -uo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd); cd "$root"
if ! command -v timeout > /dev/null; then timeout() { local s=${1%s}; shift; perl -e 'alarm shift; exec @ARGV or exit 127' "$s" "$@"; }; fi
d=out/d3d11-times; fail=0; ran=0; want=fixtures/d3d11-times/expected.txt
parts=${D3D11TIMES_PARTS:-node,chrome}
has() { case ",$parts," in *",$1,"*) return 0;; esac; return 1; }
for x in ${parts//,/ }; do case $x in node|chrome|cost) ;; *) echo "D3D11TIMES_PARTS: no part $x (node, chrome, cost)"; echo FAIL; exit 1;; esac; done
result() { printf '%-6s %-18s %s%s\n' "$1" "$2" "$3" "${4:+ ($4)}"; [ "$3" = PASS ] || fail=1; }
mkdir -p $d
fixtures/d3d11-times/build.sh $d > $d.fixture.log 2>&1 || { tail -5 $d.fixture.log; echo "the fixture did not build ($d.fixture.log)"; echo FAIL; exit 1; }
lines() { grep '^times: ' "$1" | tr -d '\r'; }
measured() { grep '^measured: ' "$1" | tr -d '\r' | sed 's/^measured: //'; }
broken() { grep -e '^gpu: WebGPU error' -e 'no translation' -e '^gpu skipped' -e '^page exception' "$1" | head -1 | cut -c1-200; }
# the lines, and whose times they are: gpu, cpu
judge() { # part, name, exit code, output, whose
  local by; by=$(grep -o '^gpu timestamps: .*' "$4" | head -1)
  if [ $3 != 0 ]; then result $1 "$2" FAIL "exit $3: $4"
  elif [ -n "$(broken "$4")" ]; then result $1 "$2" FAIL "$(broken "$4")"
  elif ! cmp -s <(lines "$4") $want; then result $1 "$2" FAIL "prints otherwise than $want: $4"; diff <(lines "$4") $want | head -6
  elif [ $5 = cpu ] && [ -n "$by" ]; then result $1 "$2" FAIL "not the CPU's time: $by ($4)"
  elif [ $5 = cpu ]; then result $1 "$2" PASS "$(grep -c . $want) lines; the CPU's time"
  elif [ -z "$by" ]; then result $1 "$2" FAIL "the device has timestamp-query, and no timestamp is the GPU's ($4)"
  elif ! measured "$4" | awk '{ one = $3; two = $7; none = $9; wait = $12; after = $17; ok = one > 0 && two >= 1.5 * one && two <= 2.7 * one && (none <= 0.1 * one || none <= 0.5) && wait >= 50 && after >= 0.4 * one && after <= 2.5 * one; exit !ok }'; then result $1 "$2" FAIL "$(measured "$4") ($4)"
  else result $1 "$2" PASS "$(measured "$4"); ${by#gpu timestamps: }"; fi
}
for w in 64:windows-x64 32:windows-x86; do
  base=${w#*:}; n=${w%%:*}; app=$d/app$n/app.wasm; exe=$d/times$n.exe
  if [ ! -f $app ] || [ ! $app -nt $exe ] || [ -n "$(find rt bases/$base tools/build-app.sh target/release/lifter -newer $app -print 2>/dev/null | head -1)" ]; then
    env JOBS=${JOBS:-2} BASE=$base tools/build-app.sh $exe $d/app$n > $d/build$n.log 2>&1 || { tail -5 $d/build$n.log; echo "times$n.exe did not lift or compile ($d/build$n.log)"; echo FAIL; exit 1; }
  fi
  if has node; then
    o=$d/node$n.txt; SW_STRICT=1 timeout 120 node web/run-node.mjs $app $exe > $o 2>&1; judge node times$n $? $o cpu
    for k in 1 2; do o=$d/node$n-clock$k.txt; SW_GPU_TRACE=$d/trace$n-$k.txt SW_STRICT=1 SW_CLOCK=16667 timeout 120 node web/run-node.mjs $app $exe > $o 2>&1; judge node "times$n, clock $k" $? $o cpu; done
    if [ -s $d/trace$n-1.txt ] && cmp -s $d/trace$n-1.txt $d/trace$n-2.txt; then result node "times$n, twice" PASS "the same $(grep -c . $d/trace$n-1.txt) records"; else result node "times$n, twice" FAIL "other records: $d/trace$n-1.txt and $d/trace$n-2.txt"; fi
    ran=1
  fi
done
chrome=${CHROME:-}; [ -n "$chrome" ] || { [ "$(uname)" = Darwin ] && chrome="/Applications/Google Chrome.app/Contents/MacOS/Google Chrome" || chrome=google-chrome; }
if [ ! -x "$chrome" ] && ! command -v "$chrome" > /dev/null; then echo "chrome: skipped (no $chrome)"
else
  # (what the page's device has is said by a page script)
  tell='const ask = GPUAdapter.prototype.requestDevice; GPUAdapter.prototype.requestDevice = async function (d) { const v = await ask.call(this, d); console.log(`device: timestamp-query ${v.features.has("timestamp-query")}`); return v; };'
  # (and one that ends the device at the 20th time a buffer is mapped to be read)
  lose='const ask = GPUAdapter.prototype.requestDevice, map = GPUBuffer.prototype.mapAsync; let n = 0, dev; GPUAdapter.prototype.requestDevice = async function (d) { return dev = await ask.call(this, d); }; GPUBuffer.prototype.mapAsync = function (...a) { const p = map.apply(this, a); if (++n === 20) dev.destroy(); return p; };'
  if has chrome; then
    for n in 64 32; do
      app=$d/app$n/app.wasm; exe=$d/times$n.exe
      o=$d/chrome$n.txt; env CHROME="$chrome" INIT_SCRIPT="$tell" SW_STRICT=1 TIMEOUT=240 timeout 300 node tools/run-chrome.mjs $app $exe > $o 2>&1; rc=$?
      judge chrome times$n $rc $o "$(grep -q 'timestamp-query true' $o && echo gpu || echo cpu)"
    done
    o=$d/chrome64-without.txt; env CHROME="$chrome" PAGE=without=timestamp-query SW_STRICT=1 TIMEOUT=240 timeout 300 node tools/run-chrome.mjs $d/app64/app.wasm $d/times64.exe > $o 2>&1; judge chrome "times64, without" $? $o cpu
    o=$d/chrome64-lost.txt; env CHROME="$chrome" INIT_SCRIPT="$lose" TIMEOUT=100 timeout 120 node tools/run-chrome.mjs $d/app64/app.wasm $d/times64.exe > $o 2>&1; rc=$?
    if grep -q '^gpu timestamps: ' $o && ! grep -q 'gpu: device lost' $o; then result chrome "times64, lost" FAIL "the device was not lost: $o"
    elif [ $rc != 0 ] || ! grep -q '^times: 0 behind the one before' $o || ! grep -q '^times: done' $o; then result chrome "times64, lost" FAIL "exit $rc: $o"
    else result chrome "times64, lost" PASS "every timestamp answered, none behind the one before"; fi
    ran=1
  fi
  if has cost; then
    for k in 0 2 20 0 2 20; do o=$d/cost-$k.txt; env CHROME="$chrome" PAGE=pace=off SW_PACE=off TIMEOUT=240 timeout 300 node tools/run-chrome.mjs $d/app64/app.wasm $d/times64.exe --cost 1500 $k > $o 2>&1 || fail=1; lines $o; grep '^gpu timestamps' $o; done
    ran=1
  fi
fi
[ $ran = 1 ] || { echo "no part ran"; fail=1; }
[ $fail = 0 ] && echo PASS || echo FAIL; exit $fail
