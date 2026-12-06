#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/gfx/d3d11.sh: the Direct3D 11 fixtures (fixtures/d3d11: triangle, cube, rtt, compute, textures, msaa), built with their
# shaders compiled by Microsoft's d3dcompiler_47.dll under Wine (fixtures/d3d11/build.sh), then:
# 1. run under Wine (the oracle: Direct3D 11 on wined3d and llvmpipe) with --save: what they print, the checksums of
#    their last frames and the compute shader's numbers included, must be fixtures/d3d11/expected.txt, and their
#    pictures go to out/oracle/d3d11/<name>.png. D3D11_RECORD=1 records expected.txt again.
# 2. the six lifted (rt/windows-x64/d3d11.c) and run strict in Node (the null GPU back end): they must print what
#    they print under Wine, without a checksum (Node draws nothing), without the compute shader's numbers (nor
#    does it run compute shaders), without pixels read back (`<n>:` before them) and without lines that say "gpu"
#    (what the GPU counted).
# 3. with WGSL for their shaders (tools/shader-prep.mjs, the SH line's; SHADER_PREP=<path> another) and Chrome: each
#    played in headless Chrome with fixtures/d3d11/sessions/<name>.json; its shot is set against Wine's picture
#    (tools/oracle-wine/shot-compare.py): pixels more than 2 levels apart at most the share in `limit` below. The
#    compute fixture with --save: all it prints, its 64 items and its frame's checksum, must be Wine's. textures and
#    msaa run with --save too, in the same run as their shot: all they print but their checksums must be Wine's.
# Environment: D3DCOMPILER (see build.sh), ORACLE_DISPLAY (default :81), JOBS (compiles, default 2).
set -uo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd); cd "$root"
d=out/d3d11; o=out/oracle/d3d11; fail=0
fixtures/d3d11/build.sh $d > $d.build.log 2>&1 || { echo "the fixtures did not build ($d.build.log)"; exit 1; }
export ORACLE_DISPLAY=${ORACLE_DISPLAY:-:81} ORACLE_SOUND=0 ORACLE_RUN=$root/$d/oracle
mkdir -p $o
(cd $d/game && for p in triangle cube rtt compute textures msaa; do timeout 120 "$root/tools/oracle-wine/oracle.sh" run d3d11 $p.exe --save; done) > $o/got.txt 2>&1
mv $d/game/*.png $o/ 2>/dev/null
if [ "${D3D11_RECORD:-0}" = 1 ]; then cp $o/got.txt fixtures/d3d11/expected.txt; echo "recorded fixtures/d3d11/expected.txt"; fi
if cmp -s $o/got.txt fixtures/d3d11/expected.txt; then echo "Wine: the six fixtures print fixtures/d3d11/expected.txt ($(grep -c checksum $o/got.txt) frames' checksums, 64 items); pictures in $o"
else echo "Wine: differs from fixtures/d3d11/expected.txt (< now, > recorded):"; diff $o/got.txt fixtures/d3d11/expected.txt | head -8; fail=1; fi

# 2. lifted, strict in Node
progs="triangle cube rtt textures msaa"
for p in $progs compute; do
  [ $d/wasm-$p/app.wasm -nt $d/game/$p.exe ] && [ $d/wasm-$p/app.wasm -nt rt/windows-x64/d3d11.c ] && continue
  JOBS=${JOBS:-2} BASE=windows-x64 tools/build-app.sh $d/game/$p.exe $d/wasm-$p > $d/build-$p.log 2>&1 || { echo "$p: did not lift or compile ($d/build-$p.log)"; fail=1; }
done
for p in $progs compute; do
  SW_STRICT=1 SW_CLOCK=16667 timeout 300 node web/run-node.mjs $d/wasm-$p/app.wasm $d/game/$p.exe > $d/node-$p.txt 2>&1; rc=$?
  grep "^$p: " fixtures/d3d11/expected.txt | grep -v -e checksum -e '[0-9]:[0-9]' -e sum -e ' gpu ' | tr -d "\r" > $d/node-$p.want
  if [ $rc = 0 ] && grep "^$p: " $d/node-$p.txt | grep -v -e '[0-9]:[0-9]' -e sum -e ' gpu ' | cmp -s - $d/node-$p.want; then :
  else echo "Node: $p exits $rc or prints otherwise than under Wine ($d/node-$p.txt):"; grep -v '^pisco: d3d11: device' $d/node-$p.txt | tail -4; fail=1; fi
done
[ $fail = 0 ] && echo "Node (strict): $progs compute run and print what they print under Wine"

# 3. in Chrome, against Wine's pictures
declare -A limit=([triangle]=0 [cube]=1.5 [rtt]=0.5 [textures]=1 [msaa]=1.5)
prep=${SHADER_PREP:-tools/shader-prep.mjs}; chrome=${CHROME:-google-chrome}
if [ ! -f "$prep" ]; then echo "Chrome: skipped (no $prep: the SH line's DXBC-to-WGSL translator makes the fixtures' WGSL)"
elif ! command -v "$chrome" > /dev/null; then echo "Chrome: skipped (no $chrome)"
else
  node "$prep" $d/cso/*.cso --out $d/game/shaders > $d/shader-prep.log 2>&1 || { echo "shader-prep failed ($d/shader-prep.log)"; fail=1; }
  for p in $progs; do
    rm -f $d/wasm-$p/shots/$p.png
    save=; case $p in textures|msaa) save=--save;; esac
    SW_SESSION=fixtures/d3d11/sessions/$p.json SW_CLOCK=16667 TIMEOUT=240 timeout 300 node tools/run-chrome.mjs $d/wasm-$p/app.wasm $d/game/$p.exe --frames 60 $save > $d/chrome-$p.txt 2>&1
    if [ -n "$save" ]; then
      if grep "^$p: " $d/chrome-$p.txt | grep -v -e checksum -e ' frames$' | cmp -s - <(grep "^$p: " fixtures/d3d11/expected.txt | tr -d '\r' | grep -v -e checksum -e ' frames$'); then echo "Chrome: $p prints what it prints under Wine (but its checksum)"
      else echo "Chrome: $p prints otherwise than under Wine ($d/chrome-$p.txt):"; diff <(grep "^$p: " $d/chrome-$p.txt | grep -v -e checksum -e ' frames$') <(grep "^$p: " fixtures/d3d11/expected.txt | tr -d '\r' | grep -v -e checksum -e ' frames$') | head -6; fail=1; fi
    fi
    [ -f $d/wasm-$p/shots/$p.png ] || { echo "Chrome: $p took no shot ($d/chrome-$p.txt)"; fail=1; continue; }
    line=$(python3 tools/oracle-wine/shot-compare.py $d/wasm-$p/shots/$p.png $o/$p.png --threshold 2 --diff $d/$p-diff.png | tail -1)
    share=$(echo "$line" | awk '{print $4}'); largest=$(echo "$line" | awk '{print $6}')
    if awk "BEGIN{exit !($share <= ${limit[$p]})}"; then echo "Chrome: $p: $share % of the pixels more than 2 levels from Wine's (at most ${limit[$p]}), largest $largest"
    else echo "Chrome: $p: $share % of the pixels more than 2 levels from Wine's, over ${limit[$p]} ($d/$p-diff.png)"; fail=1; fi
  done
  SW_CLOCK=16667 TIMEOUT=240 timeout 300 node tools/run-chrome.mjs $d/wasm-compute/app.wasm $d/game/compute.exe --save > $d/chrome-compute.txt 2>&1
  if grep '^compute: ' $d/chrome-compute.txt | cmp -s - <(grep '^compute: ' fixtures/d3d11/expected.txt | tr -d '\r'); then echo "Chrome: compute prints what it prints under Wine: its 64 items, their sum and its frame's checksum"
  else echo "Chrome: compute prints otherwise than under Wine ($d/chrome-compute.txt):"; diff <(grep '^compute: ' $d/chrome-compute.txt) <(grep '^compute: ' fixtures/d3d11/expected.txt | tr -d '\r') | head -4; fail=1; fi
fi
[ $fail = 0 ] && echo PASS || echo FAIL; exit $fail
