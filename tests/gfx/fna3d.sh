#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/gfx/fna3d.sh: a program of our own on SDL2 and FNA3D (fixtures/fna3d), the libraries Super Hexagon stands on
# (docs/super-hexagon.md): SDL's window, sound and events for a 32-bit app, and FNA3D's Direct3D 11 device, its shaders
# compiled at run time by Microsoft's HLSL compiler, lifted with it. No game files. Each said as PASS or FAIL:
# box     SDL's message box: its text is said, and SDL is told no dialog is made
# node    strict in Node (the null GPU back end): exit 0, a sound device that asks for sound, every record consistent
# chrome  strict in headless Chrome: exit 0, no WebGPU error, and the lines of fixtures/fna3d/expected.txt, which are
#         Wine's: the effect's parameters and the pixels read back
# FNA3D_PARTS=box,node,chrome chooses the parts (default all). A run where no part ran is a FAIL.
# Environment: D3DCOMPILER32 (Microsoft's 32-bit d3dcompiler_47.dll), MINGW, DEPS (fixtures/fna3d/build.sh), JOBS
# (compiles, default 2), CHROME. The first build is minutes (the compiler DLL is half a million instructions).
set -uo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd); cd "$root"
if ! command -v timeout > /dev/null; then timeout() { local s=${1%s}; shift; perl -e 'alarm shift; exec @ARGV or exit 127' "$s" "$@"; }; fi
d=out/fna3d; fail=0; ran=0; exe=$d/stage/fna3d.exe; w=$d/wasm/app.wasm; parts=${FNA3D_PARTS:-box,node,chrome}
want() { case ",$parts," in *",$1,"*) return 0;; esac; return 1; }
for x in ${parts//,/ }; do case $x in box|node|chrome) ;; *) echo "FNA3D_PARTS: no part $x (box, node, chrome)"; echo FAIL; exit 1;; esac; done
result() { printf '%-6s %s%s\n' "$1" "$2" "${3:+ ($3)}"; ran=$((ran + 1)); [ "$2" = PASS ] || fail=1; }
[ -f "${D3DCOMPILER32:-}" ] || { echo "fna3d: no D3DCOMPILER32"; echo FAIL; exit 1; }
mkdir -p $d
fixtures/fna3d/build.sh $d > $d/fixture.log 2>&1 || { tail -5 $d/fixture.log; echo "the fixture did not build ($d/fixture.log)"; echo FAIL; exit 1; }
cmp -s "$D3DCOMPILER32" $d/stage/d3dcompiler_47.dll || cp "$D3DCOMPILER32" $d/stage/d3dcompiler_47.dll
if [ ! -f $w ] || [ ! $w -nt $exe ] || [ ! $w -nt $d/stage/d3dcompiler_47.dll ] || [ -n "$(find rt bases/windows-x86 tools/build-app.sh target/release/lifter -newer $w -print 2>/dev/null | head -1)" ]; then
  env BASE=windows-x86 OPT=-O1 SPLIT=16 JOBS=${JOBS:-2} LOAD="$root/$d/stage/d3dcompiler_47.dll=d3dcompiler_47.dll" tools/build-app.sh $exe $d/wasm > $d/build.log 2>&1 || { tail -5 $d/build.log; echo "the fixture did not lift or compile ($d/build.log)"; echo FAIL; exit 1; }
fi
same() { cmp -s <(tr -d '\r' < "$1" | grep -E '^fna3d: (effect|pixel|done)') fixtures/fna3d/expected.txt; }
if want box; then
  SW_STRICT=1 SW_CLOCK=16667 timeout 120 node web/run-node.mjs $w $exe --box > $d/box.txt 2>&1; rc=$?
  if [ $rc != 0 ]; then result box FAIL "exit $rc: $d/box.txt"
  elif ! grep -q '^pisco: message box: A title | The first line' $d/box.txt || ! grep -q '^fna3d: box -1 ' $d/box.txt; then result box FAIL "$d/box.txt"
  else result box PASS "its title and text are said"; fi
fi
if want node; then
  SW_STRICT=1 SW_CLOCK=16667 timeout 120 node web/run-node.mjs $w $exe > $d/node.txt 2>&1; rc=$?
  if [ $rc != 0 ]; then result node FAIL "exit $rc: $d/node.txt"
  elif ! grep -q '^fna3d: done' $d/node.txt || ! grep -q '^fna3d: sound asked for: yes' $d/node.txt; then result node FAIL "not to its end, or no sound: $d/node.txt"
  elif ! grep -q '^pisco: gpu (null back end): .* 0 of the records were inconsistent$' $d/node.txt; then result node FAIL "$(grep '^pisco: gpu' $d/node.txt | head -1)"
  else result node PASS "60 frames, sound, every record consistent"; fi
fi
if want chrome; then
  chrome=${CHROME:-}; [ -n "$chrome" ] || { [ "$(uname)" = Darwin ] && chrome="/Applications/Google Chrome.app/Contents/MacOS/Google Chrome" || chrome=google-chrome; }
  if [ ! -x "$chrome" ] && ! command -v "$chrome" > /dev/null; then echo "chrome: skipped (no $chrome)"
  else
    o=$d/chrome.txt; CHROME="$chrome" SW_STRICT=1 SW_CLOCK=16667 TIMEOUT=240 timeout 300 node tools/run-chrome.mjs $w $exe > $o 2>&1; rc=$?
    if [ $rc != 0 ]; then result chrome FAIL "exit $rc: $o"
    elif grep -q -e '^gpu: WebGPU error' -e 'no translation' -e '^gpu: pipeline ' -e '^page exception' $o; then result chrome FAIL "$(grep -e '^gpu: WebGPU error' -e 'no translation' -e '^gpu: pipeline ' -e '^page exception' $o | head -1 | cut -c1-200)"
    elif ! same $o; then result chrome FAIL "prints otherwise than Wine: $o"; diff <(tr -d '\r' < $o | grep -E '^fna3d: (effect|pixel|done)') fixtures/fna3d/expected.txt | head -6
    else result chrome PASS "the pixels are Wine's"; fi
  fi
fi
[ $ran != 0 ] || { echo "fna3d: no part ran"; fail=1; }
[ $fail = 0 ] && echo PASS || echo FAIL; exit $fail
