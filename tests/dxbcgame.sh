#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/dxbcgame.sh <file or folder>...: a game's own Direct3D shaders (every DXBC container in the files, such as
# BioShock Remastered's ShaderCache.pcs11) through what tests/dxbcdiff.sh does with ours: each distinct container
# translated by web/gpu/dxbc2wgsl.js, its WGSL validated by naga, then run in headless Chrome on random inputs and
# compared with the reference interpreter (tools/dxbc-wgsl/diffcheck.mjs; DXBCDIFF_GPU: host, the machine's GPU, by
# default, or swiftshader). What it writes stays in out/dxbcgame; it prints counts.
set -uo pipefail
root=$(cd "$(dirname "$0")/.." && pwd); cd "$root"
out=out/dxbcgame; rm -rf "$out"; mkdir -p "$out"
node tools/dxbc-wgsl/diffcheck.mjs --wgsl "$out/wgsl" "$@" 2> /dev/null; ok=$?
if command -v naga > /dev/null; then
  find "$out/wgsl" -name '*.wgsl' | xargs -P 4 -n 200 sh -c 'for f; do naga "$f" > /dev/null 2>&1 || echo "$f"; done' _ > "$out/naga-refused.txt"
  bad=$(wc -l < "$out/naga-refused.txt" | tr -d ' ')
  if [ "$bad" = 0 ]; then said="naga validates all $(find "$out/wgsl" -name '*.wgsl' | wc -l | tr -d ' ')"
  else said="naga refuses $bad (in $out/naga-refused.txt)"; ok=1; fi
else said="no naga: the WGSL is not validated (tools/setup-toolchain.sh naga)"; fi
echo "$said"
rm -rf "$out/wgsl"
chrome=${CHROME:-google-chrome}; [ "$(uname)" = Darwin ] && chrome=${CHROME:-/Applications/Google Chrome.app/Contents/MacOS/Google Chrome}
if ! command -v "$chrome" > /dev/null && [ ! -x "$chrome" ]; then echo "no Chrome (CHROME): not run against the reference"; exit $ok; fi
CHROME=$chrome node tools/dxbc-wgsl/diffcheck.mjs --gpu "${DXBCDIFF_GPU:-host}" --json "$out/results.json" "$@" 2> "$out/progress.txt" || ok=1
echo "$said"; exit $ok
