#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/gfx/runtime-shaders.sh: shaders the GPU back end translates at run time (web/gpu/dxbc2wgsl.js), from the bytes
# a pipeline state carries, when the image has no translation for them (a shader the app compiled with D3DCompile).
# fixtures/d3d11-runtime/runtime.c draws with three DXBC shaders of ezEngine's release (from its zip's shader cache,
# put into the program as bytes here), lifted, then:
# 1. in Node, strict, with no shaders/ folder: the null back end translates the three, and the program prints its frames
# 2. in headless Chrome with their WGSL made ahead of time (tools/shader-prep.mjs), then again without it: the second
#    run translates all three in the page, and the frame it reads back (its checksum and five pixels) and its shot
#    must be the first run's, byte for byte
# Environment: EZ_ZIP (default ~/games/ezEngine.Release.26.9.0.zip), MINGW (llvm-mingw), CHROME, JOBS (compiles, default 1).
set -uo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd); cd "$root"
d=out/runtime-shaders; fail=0
EZ_ZIP=${EZ_ZIP:-$HOME/games/ezEngine.Release.26.9.0.zip}; MINGW=${MINGW:-$HOME/tools/llvm-mingw-20261117-ucrt-ubuntu-22.04-x86_64}
cache=$d/ez/ezEngine.Release.26.9.0/Output/ShaderCache/DX11_SM50
mkdir -p $d/gen $d/game
[ -d $cache ] || unzip -q -o "$EZ_ZIP" 'ezEngine.Release.26.9.0/Output/ShaderCache/DX11_SM50/*.ezShaderStage' -d $d/ez || { echo "no shader cache in $EZ_ZIP"; exit 1; }
# the three containers, by their digests, as C arrays
node - $cache $d/gen/shaders.h $d/cso <<'EOF' || { echo "the three shaders are not in the release's cache"; exit 1; }
const fs = require('fs'), path = require('path'), [cache, out, cso] = process.argv.slice(2);
const want = { '9b4e5557686b44caf4f76cc476f1e3a3': 'ez_vs', '1ca4ee2a1ed3bb57c20a8e49ae76e95d': 'ez_gradient_ps', '7f757d1b329e11e5107f374e122d0a4f': 'ez_copy_ps' }, got = {};
for (const f of fs.readdirSync(cache)) {
  const b = fs.readFileSync(path.join(cache, f));
  for (let at = b.indexOf('DXBC'); at >= 0 && at + 32 <= b.length; at = b.indexOf('DXBC', at + 4)) {
    const digest = b.subarray(at + 4, at + 20).toString('hex'), size = b.readUInt32LE(at + 24);
    if (want[digest] && at + size <= b.length) got[want[digest]] = b.subarray(at, at + size);
  }
}
if (Object.keys(got).length !== 3) process.exit(1);
fs.mkdirSync(cso, { recursive: true });
let h = '';
for (const [name, c] of Object.entries(got)) { fs.writeFileSync(path.join(cso, `${name}.cso`), c); h += `static const unsigned char ${name}[] = {${Array.from(c).join(',')}};\n`; }
fs.writeFileSync(out, h);
EOF
"$MINGW/bin/x86_64-w64-mingw32-clang" -O2 -I$d/gen fixtures/d3d11-runtime/runtime.c -o $d/game/runtime.exe -ld3d11 -ldxgi -ldxguid -luuid -luser32 -lgdi32 || { echo "runtime.c did not build"; exit 1; }
if ! { [ $d/app/app.wasm -nt $d/game/runtime.exe ] && [ $d/app/app.wasm -nt rt/windows-x64/d3d11.c ]; }; then
  JOBS=${JOBS:-1} BASE=windows-x64 tools/build-app.sh $d/game/runtime.exe $d/app > $d/build.log 2>&1 || { echo "runtime.exe did not lift or compile ($d/build.log)"; exit 1; }
fi
want="runtime: 10 frames"

# 1. Node: no translations beside the program
rm -rf $d/game/shaders
SW_STRICT=1 SW_CLOCK=16667 timeout 300 node web/run-node.mjs $d/app/app.wasm $d/game/runtime.exe > $d/node.txt 2>&1; rc=$?
n=$(grep -c 'translated at run time' $d/node.txt)
if [ $rc = 0 ] && [ "$n" = 3 ] && grep -qx "$want" $d/node.txt && ! grep -q 'no translation' $d/node.txt; then echo "Node: the null back end translates the three shaders at run time; runtime prints its frames"
else echo "Node: exits $rc, $n shaders translated at run time ($d/node.txt):"; grep -e 'translat' -e '^runtime' $d/node.txt | head -4; fail=1; fi

# 2. Chrome: ahead of time, then at run time
chrome=${CHROME:-google-chrome}
if ! command -v "$chrome" > /dev/null; then echo "Chrome: skipped (no $chrome)"; else
  for run in ahead runtime; do
    rm -rf $d/game/shaders $d/app/shots
    [ $run = ahead ] && { node tools/shader-prep.mjs $d/cso/*.cso --out $d/game/shaders > $d/prep.log 2>&1 || { echo "shader-prep failed ($d/prep.log)"; fail=1; }; }
    SW_SESSION=fixtures/d3d11-runtime/session.json SW_CLOCK=16667 TIMEOUT=240 timeout 300 node tools/run-chrome.mjs $d/app/app.wasm $d/game/runtime.exe --frames 60 --save > $d/chrome-$run.txt 2>&1
    grep '^runtime: 320x240 checksum' $d/chrome-$run.txt > $d/$run.sum
    cp $d/app/shots/runtime.png $d/$run.png 2>/dev/null || { echo "Chrome ($run): no shot ($d/chrome-$run.txt)"; fail=1; }
  done
  n=$(grep -c 'translated at run time' $d/chrome-runtime.txt); m=$(grep -c 'translated at run time' $d/chrome-ahead.txt)
  if [ "$n" = 3 ] && [ "$m" = 0 ] && ! grep -q 'no translation' $d/chrome-runtime.txt; then echo "Chrome: without shaders/, the page translates the three at run time ($(grep -o '([0-9.]* ms)' $d/chrome-runtime.txt | tr '\n' ' '| sed 's/ $//'))"
  else echo "Chrome: $n shaders translated at run time without shaders/, $m with it ($d/chrome-runtime.txt)"; fail=1; fi
  if [ -s $d/ahead.sum ] && cmp -s $d/ahead.sum $d/runtime.sum; then echo "Chrome: the frame read back is the same either way: $(cut -d' ' -f3,4 $d/runtime.sum)"
  else echo "Chrome: the frames read back differ:"; cat $d/ahead.sum $d/runtime.sum; fail=1; fi
  if [ -f $d/ahead.png ] && cmp -s $d/ahead.png $d/runtime.png; then echo "Chrome: the shots are the same, byte for byte ($d/ahead.png, $d/runtime.png)"
  else echo "Chrome: the shots differ ($d/ahead.png, $d/runtime.png)"; fail=1; fi
fi
[ $fail = 0 ] && echo PASS || echo FAIL; exit $fail
