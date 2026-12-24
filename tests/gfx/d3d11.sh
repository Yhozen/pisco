#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/gfx/d3d11.sh: the Direct3D 11 fixtures (fixtures/d3d11: triangle, cube, rtt, compute, textures, msaa, indirect), built with their
# shaders compiled by Microsoft's d3dcompiler_47.dll under Wine (fixtures/d3d11/build.sh), then:
# 1. run under Wine (the oracle: Direct3D 11 on wined3d and llvmpipe) with --save: what they print, the checksums of
#    their last frames and the compute shader's numbers included, must be fixtures/d3d11/expected.txt, and their
#    pictures go to out/oracle/d3d11/<name>.png. D3D11_RECORD=1 records expected.txt again.
# 2. the seven lifted (rt/windows/d3d11.c) and run strict in Node (the null GPU back end): they must print what
#    they print under Wine, without a checksum (Node draws nothing), without the compute shader's numbers (nor
#    does it run compute shaders), without pixels read back (`<n>:` before them) and without lines that say "gpu"
#    (what the GPU counted).
# 3. with WGSL for their shaders (tools/shader-prep.mjs, the SH line's; SHADER_PREP=<path> another) and Chrome: each
#    played in headless Chrome with fixtures/d3d11/sessions/<name>.json; its shot is set against Wine's picture
#    (tools/oracle-wine/shot-compare.py): pixels more than 2 levels apart at most the share in `limit` below. The
#    compute fixture with --save: all it prints, its 64 items and its frame's checksum, must be Wine's. textures,
#    msaa and indirect run with --save too, in the same run as their shot: all they print but their checksums must be Wine's.
# D3D11_WIDTH=wasm64 (tests/run.sh d3d11w64): steps 2 and 3 with the seven built as wasm64 with the high heap
# (tools/build-app.sh WIDTH=wasm64 HIGH_HEAP=1), so that every resource's memory, the GPU ring, the descriptor arena and
# the fences sit above 4 GiB: what they print and draw must be the same; Node's GPU trace must show a buffer's guest
# memory above 4 GiB.
# copy (fixtures/d3d12/copy.c, Direct3D 12 without shaders: buffer copies and fences) goes along: under Wine (vkd3d), in
# Node and in Chrome it must print fixtures/d3d12/expected.txt.
# D3D11_ARCH=i686 (tests/run.sh d3d11x86): the seven as 32-bit programs (llvm-mingw's i686 compiler), under Wine's
# 32-bit side and lifted on base/windows-x86 (its library d3d11: the same rt/windows/d3d11.c): the same expected.txt,
# the same limits against the pictures Wine makes of them. Without copy (Direct3D 12 is the 64-bit base's), in
# out/d3d11-x86.
# Environment: D3DCOMPILER (see build.sh), ORACLE_DISPLAY (default :81), JOBS (compiles, default 2).
set -uo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd); cd "$root"
d=out/d3d11; o=out/oracle/d3d11; fail=0
width=${D3D11_WIDTH:-wasm32}; w=wasm; build=; [ "$width" = wasm64 ] && { w=wasm64; build="WIDTH=wasm64 HIGH_HEAP=1"; }
arch=${D3D11_ARCH:-x86_64}; base=windows-x64; more="compute copy"
if [ "$arch" = i686 ]; then
  [ "$width" = wasm32 ] || { echo "D3D11_ARCH=i686 goes with wasm32 only"; exit 1; }
  d=out/d3d11-x86; o=out/oracle/d3d11-x86; base=windows-x86; more=compute
fi
export D3D11_ARCH=$arch
fixtures/d3d11/build.sh $d > $d.build.log 2>&1 || { echo "the fixtures did not build ($d.build.log)"; exit 1; }
export ORACLE_DISPLAY=${ORACLE_DISPLAY:-:81} ORACLE_SOUND=0 ORACLE_RUN=$root/$d/oracle
mkdir -p $o
(cd $d/game && for p in triangle cube rtt compute textures msaa indirect; do timeout 120 "$root/tools/oracle-wine/oracle.sh" run d3d11 $p.exe --save; done) > $o/got.txt 2>&1
mv $d/game/*.png $o/ 2>/dev/null
if [ $arch = x86_64 ]; then
  (cd $d/game && timeout 120 "$root/tools/oracle-wine/oracle.sh" run d3d11 copy.exe --gpu) > $o/copy.txt 2>&1
  if tr -d "\r" < $o/copy.txt | cmp -s - fixtures/d3d12/expected.txt; then echo "Wine: copy (Direct3D 12 on vkd3d) prints fixtures/d3d12/expected.txt"
  else echo "Wine: copy differs from fixtures/d3d12/expected.txt ($o/copy.txt)"; fail=1; fi
fi
if [ "${D3D11_RECORD:-0}" = 1 ] && [ $arch = x86_64 ]; then cp $o/got.txt fixtures/d3d11/expected.txt; echo "recorded fixtures/d3d11/expected.txt"; fi
if cmp -s $o/got.txt fixtures/d3d11/expected.txt; then echo "Wine ($arch): the seven fixtures print fixtures/d3d11/expected.txt ($(grep -c checksum $o/got.txt) frames' checksums, 64 items); pictures in $o"
else echo "Wine ($arch): differs from fixtures/d3d11/expected.txt (< now, > recorded):"; diff $o/got.txt fixtures/d3d11/expected.txt | head -8; fail=1; fi

# 2. lifted, strict in Node
progs="triangle cube rtt textures msaa indirect"
for p in $progs $more; do
  [ $d/$w-$p/app.wasm -nt $d/game/$p.exe ] && [ $d/$w-$p/app.wasm -nt rt/windows/d3d11.c ] && [ $d/$w-$p/app.wasm -nt rt/gdk/d3d12.c ] && continue
  env JOBS=${JOBS:-2} BASE=$base $build tools/build-app.sh $d/game/$p.exe $d/$w-$p > $d/build-$w-$p.log 2>&1 || { echo "$p: did not lift or compile as $width ($d/build-$w-$p.log)"; fail=1; }
done
high=0
for p in $progs $more; do
  SW_GPU_TRACE=$d/node-$w-$p.trace SW_STRICT=1 SW_CLOCK=16667 timeout 300 node web/run-node.mjs $d/$w-$p/app.wasm $d/game/$p.exe > $d/node-$w-$p.txt 2>&1; rc=$?
  # (copy, Direct3D 12's, copies only between buffers the CPU sees here: all it prints is Wine's)
  drop=(-e checksum -e '[0-9]:[0-9]' -e sum -e ' gpu '); [ $p = copy ] && drop=(-e '^$')
  { [ $p = copy ] && cat fixtures/d3d12/expected.txt || grep "^$p: " fixtures/d3d11/expected.txt; } | grep -v "${drop[@]}" | tr -d "\r" > $d/node-$p.want
  if [ $rc = 0 ] && grep "^$p: " $d/node-$w-$p.txt | grep -v "${drop[@]}" | cmp -s - $d/node-$p.want; then :
  else echo "Node ($width): $p exits $rc or prints otherwise than under Wine ($d/node-$w-$p.txt):"; grep -v '^pisco: d3d11: device' $d/node-$w-$p.txt | tail -4; fail=1; fi
  # the trace's resources with guest memory: in wasm64 with the high heap, above 4 GiB (9 hex digits or more)
  if [ "$width" = wasm64 ]; then
    if grep -q ' backing 0x[0-9a-f]\{9,\}$' $d/node-$w-$p.trace && ! grep -q ' backing 0x[0-9a-f]\{1,8\}$' $d/node-$w-$p.trace; then high=$((high + 1))
    else echo "Node ($width): $p has a resource's memory below 4 GiB, or none ($d/node-$w-$p.trace)"; fail=1; fi
  fi
done
[ $fail = 0 ] && echo "Node (strict, $width, $base): $progs $more run and print what they print under Wine"
[ "$width" = wasm64 ] && [ $fail = 0 ] && echo "Node ($width): in all $high, every buffer's guest memory is above 4 GiB"

# 3. in Chrome, against Wine's pictures
limit() { case $1 in triangle) echo 0;; cube|msaa) echo 1.5;; rtt|indirect) echo 0.5;; textures) echo 1;; esac; }   # (a program's; bash 3.2, macOS's, has no arrays by name)
prep=${SHADER_PREP:-tools/shader-prep.mjs}; chrome=${CHROME:-google-chrome}
if [ ! -f "$prep" ]; then echo "Chrome ($width): skipped (no $prep: the SH line's DXBC-to-WGSL translator makes the fixtures' WGSL)"
elif ! command -v "$chrome" > /dev/null; then echo "Chrome ($width): skipped (no $chrome)"
else
  node "$prep" $d/cso/*.cso --out $d/game/shaders > $d/shader-prep.log 2>&1 || { echo "shader-prep failed ($d/shader-prep.log)"; fail=1; }
  for p in $progs; do
    rm -f $d/$w-$p/shots/$p.png
    save=; case $p in textures|msaa|indirect) save=--save;; esac
    SW_SESSION=fixtures/d3d11/sessions/$p.json SW_CLOCK=16667 TIMEOUT=240 timeout 300 node tools/run-chrome.mjs $d/$w-$p/app.wasm $d/game/$p.exe --frames 60 $save > $d/chrome-$w-$p.txt 2>&1
    if [ -n "$save" ]; then
      if grep "^$p: " $d/chrome-$w-$p.txt | grep -v -e checksum -e ' frames$' | cmp -s - <(grep "^$p: " fixtures/d3d11/expected.txt | tr -d '\r' | grep -v -e checksum -e ' frames$'); then echo "Chrome ($width): $p prints what it prints under Wine (but its checksum)"
      else echo "Chrome ($width): $p prints otherwise than under Wine ($d/chrome-$w-$p.txt):"; diff <(grep "^$p: " $d/chrome-$w-$p.txt | grep -v -e checksum -e ' frames$') <(grep "^$p: " fixtures/d3d11/expected.txt | tr -d '\r' | grep -v -e checksum -e ' frames$') | head -6; fail=1; fi
    fi
    [ -f $d/$w-$p/shots/$p.png ] || { echo "Chrome ($width): $p took no shot ($d/chrome-$w-$p.txt)"; fail=1; continue; }
    line=$(python3 tools/oracle-wine/shot-compare.py $d/$w-$p/shots/$p.png $o/$p.png --threshold 2 --diff $d/$w-$p-diff.png | tail -1)
    share=$(echo "$line" | awk '{print $4}'); largest=$(echo "$line" | awk '{print $6}')
    most=$(limit $p)
    if awk "BEGIN{exit !($share <= $most)}"; then echo "Chrome ($width): $p: $share % of the pixels more than 2 levels from Wine's (at most $most), largest $largest"
    else echo "Chrome ($width): $p: $share % of the pixels more than 2 levels from Wine's, over $most ($d/$w-$p-diff.png)"; fail=1; fi
  done
  SW_CLOCK=16667 TIMEOUT=240 timeout 300 node tools/run-chrome.mjs $d/$w-compute/app.wasm $d/game/compute.exe --save > $d/chrome-$w-compute.txt 2>&1
  if grep '^compute: ' $d/chrome-$w-compute.txt | cmp -s - <(grep '^compute: ' fixtures/d3d11/expected.txt | tr -d '\r'); then echo "Chrome ($width): compute prints what it prints under Wine: its 64 items, their sum and its frame's checksum"
  else echo "Chrome ($width): compute prints otherwise than under Wine ($d/chrome-$w-compute.txt):"; diff <(grep '^compute: ' $d/chrome-$w-compute.txt) <(grep '^compute: ' fixtures/d3d11/expected.txt | tr -d '\r') | head -4; fail=1; fi
  if [ $arch = x86_64 ]; then
    SW_CLOCK=16667 TIMEOUT=240 timeout 300 node tools/run-chrome.mjs $d/$w-copy/app.wasm $d/game/copy.exe --gpu > $d/chrome-$w-copy.txt 2>&1
    if grep '^copy: ' $d/chrome-$w-copy.txt | cmp -s - fixtures/d3d12/expected.txt; then echo "Chrome ($width): copy (Direct3D 12) prints what it prints under Wine: its buffers copied through the GPU, its fences"
    else echo "Chrome ($width): copy prints otherwise than under Wine ($d/chrome-$w-copy.txt):"; diff <(grep '^copy: ' $d/chrome-$w-copy.txt) fixtures/d3d12/expected.txt | head -4; fail=1; fi
  fi
fi
[ $fail = 0 ] && echo PASS || echo FAIL; exit $fail
