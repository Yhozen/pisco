#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/dxbcdiff.sh: the DXBC translator (web/gpu/dxbc2wgsl.js) against a reference interpreter of the bytecode
# (tools/dxbc-wgsl/dxbc-ref.mjs), on shaders of our own: fixtures/dxbc/diff.asm, written by hand and assembled by
# tools/dxbc-wgsl/dxbc-asm.mjs, and DXBCDIFF_RANDOM (default 300) random ones of tools/dxbc-wgsl/dxbc-gen.mjs. Each
# one translated and its WGSL validated by naga; then each run in headless Chrome (WebGPU on SwiftShader) on random
# inputs, and every output compared with the reference's (tools/dxbc-wgsl/diffcheck.mjs): a value may differ only
# where the reference met what WebGPU does not promise to do as Direct3D does (a NaN, an infinity, a denormal...).
# Chrome is CHROME (default google-chrome; Chrome's app on macOS); without it, the translation and naga only.
set -uo pipefail
root=$(cd "$(dirname "$0")/.." && pwd); cd "$root"
out=out/dxbcdiff; rm -rf "$out"; mkdir -p "$out"
n=${DXBCDIFF_RANDOM:-300}
node tests/dxbccompare.mjs || exit 1
node tools/dxbc-wgsl/diffcheck.mjs --wgsl "$out/wgsl" --random "$n" fixtures/dxbc/diff.asm 2> /dev/null || exit 1
# a table of constants is a constant of the module: as a private variable it gives the same values, and a GPU may fill
# it for each pixel (docs/spec/shaders.md#a-table-of-constants)
if grep -l '^var<private>.*=' "$out"/wgsl/*.wgsl; then echo "a private variable that starts with a value"; exit 1; fi
grep -q '^const icb' "$out"/wgsl/*.wgsl || { echo "no shader with a table of constants was made"; exit 1; }
# (an array filled with constants alone is one too; one that also takes other values is a variable)
grep -q '^const x0' "$out"/wgsl/*.wgsl || { echo "no shader with an array of constants was made"; exit 1; }
grep -q '^  var x0' "$out"/wgsl/*.wgsl || { echo "no shader with an array that is no constant was made"; exit 1; }
if command -v naga > /dev/null; then
  bad=0; for f in "$out"/wgsl/*.wgsl; do naga "$f" > /dev/null 2> "$out/naga.err" || { echo "naga refuses $f:"; head -5 "$out/naga.err"; bad=1; }; done
  [ $bad = 0 ] || exit 1
  said="naga validates all $(ls "$out"/wgsl/*.wgsl | wc -l | tr -d ' ')"
else said="no naga: the WGSL is not validated (tools/setup-toolchain.sh naga)"; fi
echo "$said"
chrome=${CHROME:-google-chrome}; [ "$(uname)" = Darwin ] && chrome=${CHROME:-/Applications/Google Chrome.app/Contents/MacOS/Google Chrome}
if ! command -v "$chrome" > /dev/null && [ ! -x "$chrome" ]; then echo "no Chrome (CHROME): not run against the reference"; exit 0; fi
CHROME=$chrome node tools/dxbc-wgsl/diffcheck.mjs --gpu swiftshader --random "$n" --json "$out/results.json" fixtures/dxbc/diff.asm 2> /dev/null; ok=$?
echo "$said"; exit $ok
