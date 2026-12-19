#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/gfx/d3d11-many.sh: Direct3D 11 and DXGI for a 32-bit Windows program and for a 64-bit one, which are the same
# sources (rt/windows/d3d11.c, rt/windows/dxgi_swapchain.c, rt/dxgi.c), on fixtures/d3d11-many: a program of our
# own that starts as a game of 2016 does (dxgi.dll by name, D3D11CreateDevice, the factory by way of the device's
# adapter, both ways to a swap chain), makes 309 shaders from bytecode it writes itself and draws 365 times a frame with them (many.c
# says with what). No game file, no shader compiler, no Wine: fixtures/d3d11-many/build.sh builds it for both
# widths, tools/build-app.sh lifts many64.exe on base/windows-x64 and many32.exe on base/windows-x86. Then, each
# said as PASS or FAIL:
# node    both, strict, in Node (the null GPU back end), 60 frames: exit 0, the lines of
#         fixtures/d3d11-many/expected.txt without those of the GPU (" gpu ") and of the display (" display"), the
#         309 shaders translated at run time (web/gpu/dxbc2wgsl.js), no record inconsistent. The two GPU traces
#         (SW_GPU_TRACE) must be the same: every record, every clear, copy, resolve and query, and every draw with
#         all the state it is drawn with (pipeline, tables, buffers, targets, viewport, scissor), once the addresses
#         are written as places in their buffers. Where a batch of commands ends is not compared: it depends on
#         how far the host had read.
#         Then many32.exe --display (the desktop as a DXGI output, ResizeTarget, full screen and back: the 32-bit
#         base has a display): expected.txt's lines without the GPU's.
#         And swap12.exe (swap12.c: a Direct3D 12 app's swap chains, which the same file serves on the 64-bit
#         base), lifted on base/windows-x64, strict: the lines of fixtures/d3d11-many/expected-swap12.txt.
# chrome  both in headless Chrome (WebGPU) with fixtures/d3d11-many/session.json: all of expected.txt's lines
#         without the display's (the frame's checksum, 52 pixels, what the two occlusion queries saw), no WebGPU
#         error, no shader without a translation, and the two shots the same byte for byte. Then many32.exe
#         --display: all of expected.txt, and the same shot again.
# D3D11MANY_PARTS=node,chrome chooses the parts (default both). A run where no part ran is a FAIL.
# Environment: MINGW (see build.sh), JOBS (compiles, default 2), CHROME.
set -uo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd); cd "$root"
if ! command -v timeout > /dev/null; then timeout() { local s=${1%s}; shift; perl -e 'alarm shift; exec @ARGV or exit 127' "$s" "$@"; }; fi
d=out/d3d11-many; fail=0; ran=0; want=fixtures/d3d11-many/expected.txt
parts=${D3D11MANY_PARTS:-node,chrome}
has() { case ",$parts," in *",$1,"*) return 0;; esac; return 1; }
for x in ${parts//,/ }; do case $x in node|chrome) ;; *) echo "D3D11MANY_PARTS: no part $x (node, chrome)"; echo FAIL; exit 1;; esac; done
result() { printf '%-6s %-18s %s%s\n' "$1" "$2" "$3" "${4:+ ($4)}"; [ "$3" = PASS ] || fail=1; }
mkdir -p $d
fixtures/d3d11-many/build.sh $d > $d.fixture.log 2>&1 || { tail -5 $d.fixture.log; echo "the fixture did not build ($d.fixture.log)"; echo FAIL; exit 1; }
for w in 64:windows-x64:many64 32:windows-x86:many32 12:windows-x64:swap12; do
  n=${w%%:*}; app=$d/app$n/app.wasm; exe=${w##*:}; w=${w%:*}
  [ $n != 12 ] || has node || continue
  if [ ! -f $app ] || [ ! $app -nt $d/$exe.exe ] || [ -n "$(find rt bases/${w##*:} tools/build-app.sh target/release/lifter -newer $app -print 2>/dev/null | head -1)" ]; then
    env JOBS=${JOBS:-2} BASE=${w##*:} tools/build-app.sh $d/$exe.exe $d/app$n > $d/build$n.log 2>&1 || { tail -5 $d/build$n.log; echo "$exe.exe did not lift or compile ($d/build$n.log)"; echo FAIL; exit 1; }
  fi
done
lines() { grep '^many: ' "$1" | tr -d '\r'; }
# same <output> <patterns...>: the program's lines are expected.txt's, the lines that match a pattern left out of both
same() { local out=$1; shift; local drop=(); for p in "$@"; do drop+=(-e "$p"); done; cmp -s <(lines "$out" | grep -v "${drop[@]}") <(grep -v "${drop[@]}" $want); }
differ() { local out=$1; shift; local drop=(); for p in "$@"; do drop+=(-e "$p"); done; diff <(lines "$out" | grep -v "${drop[@]}") <(grep -v "${drop[@]}" $want) | head -4; }

if has node; then
  ok=0
  for n in 64 32; do
    o=$d/node$n.txt
    SW_GPU_TRACE=$d/node$n.trace SW_STRICT=1 SW_CLOCK=16667 timeout 600 node web/run-node.mjs $d/app$n/app.wasm $d/many$n.exe --frames 60 > $o 2>&1; rc=$?
    t=$(grep -c 'translated at run time' $o)
    if [ $rc != 0 ]; then result node many$n FAIL "exit $rc: $o"
    elif ! same $o ' gpu ' ' display'; then result node many$n FAIL "prints otherwise than $want: $o"; differ $o ' gpu ' ' display'
    elif [ "$t" != 309 ] || grep -q 'no translation' $o; then result node many$n FAIL "$t of its 309 shaders translated at run time: $o"
    elif ! grep -q '^pisco: gpu (null back end): .* 60 presents; 0 of the records were inconsistent$' $o; then result node many$n FAIL "$(grep '^pisco: gpu (null' $o | head -1)"
    else result node many$n PASS "$(lines $o | grep -v ' gpu ' | wc -l | tr -d ' ') lines, 309 shaders translated at run time, 60 presents, all records consistent"; ok=$((ok + 1)); fi
  done
  if [ $ok = 2 ]; then
    # the two traces: a buffer's address in guest memory differs between the widths, its place in the buffer does not
    said=$(node - $d/node64.trace $d/node32.trace <<'JS'
const fs = require('fs');
// A command that sets state, and what it sets. Where a batch of commands ends depends on how far the host had read
// when a buffer was mapped again, and the app's side says all its state again before the next batch's first draw:
// so what each draw sees is compared, not where in the stream it was said.
const sets = (w) => ({ ROOTSIG: 1, PSO: 1, TOPOLOGY: 1, IB: 1, SET_RTS: 1, VIEWPORTS: 1, SCISSORS: 1, BLEND_FACTOR: 1, STENCIL_REF: 1 }[w[0]] ? w[0]
  : w[0] === 'TABLE' ? `TABLE ${w[1]} ${w[2]}` : w[0] === 'VB' ? `VB ${w[1]}` : null);
const norm = (file) => {
  const res = [], out = [], arenas = []; let state = new Map();
  // where a table is in its arena of 4 MiB (rt/windows/d3d11.c arena_room: which arena follows when the GPU was done
  // with one; the first table of each is at its beginning)
  const tableAt = (a) => { let b = arenas.find((x) => a >= x && a < x + 4194304); if (b === undefined) arenas.push(b = a); return `+${a - b}`; };
  const where = (a) => { if (!a) return '0'; const r = res.find((x) => a >= x.base && a < x.base + x.size); return r ? `${r.id}+${a - r.base}` : `?${a}`; };
  for (let l of fs.readFileSync(file, 'utf8').split('\n')) {
    let m;
    if (l.startsWith('execute ')) { state = new Map(); continue; }
    // (what the back end would send, and the reports of writes: they follow where batches end, and slots renamed
    // when the GPU was still busy with them)
    if (l.startsWith('sent ') || /^ +BUFFER_HOME /.test(l)) continue;
    if ((m = /^(resource (\d+) dim \d+ format \d+ (\d+)x.*) backing 0x([0-9a-f]+)$/.exec(l))) { res.push({ id: m[2], base: parseInt(m[4], 16), size: +m[3] }); out.push(`${m[1]} backing *`); continue; }
    if ((m = /^( +TABLE \d+ \d+) (\d+) (\d+)$/.exec(l))) l = `${m[1]} ${tableAt(+m[2] + 2 ** 32 * +m[3])}`;
    else if ((m = /^( +VB \d+ \d+) (\d+) (\d+) (.*)$/.exec(l))) l = `${m[1]} ${where(+m[2] + 2 ** 32 * +m[3])} ${m[4]}`;
    else if ((m = /^( +IB) (\d+) (\d+) (.*)$/.exec(l))) l = `${m[1]} ${where(+m[2] + 2 ** 32 * +m[3])} ${m[4]}`;
    const key = l.startsWith(' ') ? sets(l.trim().split(' ')) : null;
    if (key) state.set(key, l.trim());
    else out.push(/^ +DRAW/.test(l) ? `${l} with ${[...state.keys()].sort().map((k) => state.get(k)).join('; ')}` : l);
  }
  return out;
};
const a = norm(process.argv[2]), b = norm(process.argv[3]);
let at = 0; while (at < a.length && at < b.length && a[at] === b[at]) at++;
if (at < a.length || at < b.length) { console.log(`record ${at + 1}: ${a[at]} | ${b[at]}`.slice(0, 600)); process.exit(1); }
const count = (re) => a.filter((l) => re.test(l)).length;
console.log(`${count(/^pipeline /)} pipelines, ${count(/^ +DRAW/)} draws each with all its state, ${count(/^ +(CLEAR|COPY|RESOLVE|GENERATE|QUERY)/)} clears, copies, resolves and queries, ${count(/^present /)} presents`);
JS
    ) && result node "the two traces" PASS "the same, $said" || result node "the two traces" FAIL "they differ at $said ($d/node64.trace, $d/node32.trace)"
    o=$d/node32-display.txt
    SW_STRICT=1 SW_CLOCK=16667 timeout 600 node web/run-node.mjs $d/app32/app.wasm $d/many32.exe --frames 60 --display > $o 2>&1; rc=$?
    if [ $rc != 0 ]; then result node "many32 --display" FAIL "exit $rc: $o"
    elif ! same $o ' gpu '; then result node "many32 --display" FAIL "prints otherwise than $want: $o"; differ $o ' gpu '
    else result node "many32 --display" PASS "$(lines $o | grep -c ' display') lines of the display: an output, its modes, ResizeTarget, full screen and back"; ok=$((ok + 1)); fi
  fi
  o=$d/node-swap12.txt
  # (what the runtime logs is kept apart: the program prints a line in pieces)
  SW_STRICT=1 SW_CLOCK=16667 timeout 300 node web/run-node.mjs $d/app12/app.wasm $d/swap12.exe > $o 2> $o.log; rc=$?
  if [ $rc != 0 ]; then result node swap12 FAIL "exit $rc: $o, $o.log"
  elif ! cmp -s <(grep '^swap12: ' $o | tr -d '\r') fixtures/d3d11-many/expected-swap12.txt; then result node swap12 FAIL "prints otherwise than fixtures/d3d11-many/expected-swap12.txt: $o"; diff <(grep '^swap12: ' $o | tr -d '\r') fixtures/d3d11-many/expected-swap12.txt | head -4
  else result node swap12 PASS "$(grep -c '^swap12: ' $o) lines: three swap chains of a Direct3D 12 queue, $(grep -c '^pisco: dxgi: swap chain' $o.log) made"; fi
  ran=1
fi

if has chrome; then
  chrome=${CHROME:-}; [ -n "$chrome" ] || { [ "$(uname)" = Darwin ] && chrome="/Applications/Google Chrome.app/Contents/MacOS/Google Chrome" || chrome=google-chrome; }
  if [ ! -x "$chrome" ] && ! command -v "$chrome" > /dev/null; then echo "chrome: skipped (no $chrome)"
  else
    mkdir -p $d/shots
    # play <32|64> <name> [--display]: 0 when the run itself is right; its shot is $d/shots/<name>.png
    play() {
      local n=$1 name=$2 out=$d/chrome-$2.txt rc; shift 2
      rm -f $d/app$n/shots/many.png $d/shots/$name.png
      CHROME="$chrome" SW_STRICT=1 SW_SESSION=fixtures/d3d11-many/session.json SW_CLOCK=16667 TIMEOUT=540 timeout 600 node tools/run-chrome.mjs $d/app$n/app.wasm $d/many$n.exe --frames 60 "$@" > $out 2>&1; rc=$?
      [ $rc = 0 ] || { result chrome "$name" FAIL "exit $rc: $out"; return 1; }
      if grep -q -e '^gpu: WebGPU error' -e 'no translation' -e '^gpu: pipeline ' -e '^page exception' $out; then result chrome "$name" FAIL "WebGPU refused something: $(grep -e '^gpu: WebGPU' -e 'no translation' -e '^gpu: pipeline' -e '^page exception' $out | head -1 | cut -c1-200)"; return 1; fi
      [ -f $d/app$n/shots/many.png ] || { result chrome "$name" FAIL "no shot: $out"; return 1; }
      cp $d/app$n/shots/many.png $d/shots/$name.png
    }
    for n in 64 32; do
      if play $n many$n; then
        if same $d/chrome-many$n.txt ' display'; then result chrome many$n PASS "$(lines $d/chrome-many$n.txt | sed -n 's/^many: gpu frame \(.*\)/the frame read back: \1/p'); $(lines $d/chrome-many$n.txt | sed -n 's/^many: gpu queries: //p')"
        else result chrome many$n FAIL "prints otherwise than $want: $d/chrome-many$n.txt"; differ $d/chrome-many$n.txt ' display'; fi
      fi
    done
    if [ -f $d/shots/many64.png ] && [ -f $d/shots/many32.png ]; then
      if cmp -s $d/shots/many64.png $d/shots/many32.png; then result chrome "the two shots" PASS "the same byte for byte ($d/shots/many64.png, $d/shots/many32.png)"
      else result chrome "the two shots" FAIL "they differ ($d/shots/many64.png, $d/shots/many32.png)"; fi
    fi
    if play 32 many32-display --display; then
      if ! same $d/chrome-many32-display.txt '^$'; then result chrome "many32 --display" FAIL "prints otherwise than $want: $d/chrome-many32-display.txt"; differ $d/chrome-many32-display.txt '^$'
      elif ! cmp -s $d/shots/many32.png $d/shots/many32-display.png; then result chrome "many32 --display" FAIL "its shot is not the one without --display ($d/shots/many32-display.png)"
      else result chrome "many32 --display" PASS "all of $want, and the same shot"; fi
    fi
    ran=1
  fi
fi
[ $ran = 1 ] || { echo "no part ran"; fail=1; }
[ $fail = 0 ] && echo PASS || echo FAIL; exit $fail
