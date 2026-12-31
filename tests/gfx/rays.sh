#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/gfx/rays.sh: ray queries through Vulkan (fixtures/vulkan/vkrays.c: three scenes traced, a letter a ray) and through
# Direct3D 12 (fixtures/d3d12/rays.c: the same scenes, and structures compacted), and the other Vulkan fixtures on the native host (docs/native-host.md). Its parts, each said as PASS or FAIL:
# oracle  vkrays built for this machine, on its Vulkan loader's driver: it must print fixtures/vulkan/rays-expected.txt
#         (recorded on Mesa's llvmpipe; NVIDIA's driver on Windows prints the same)
# native  vkrays lifted, on the native host (SW_GPU=native): the same lines, and no GPU error. rays likewise:
#         fixtures/d3d12/expected-rays.txt, which NVIDIA's and Intel's drivers print on Windows 11. image: vkrays from
#         its image (pisco build with [shaders] translate), its shaders read from the image's drive. Then vkcopy, vktriangle,
#         vkcompute, vktextures, vkdepth and vkpush there: fixtures/vulkan/expected.txt (but the frame counts), and no error
#         pipeline: fixtures/d3d12/pipeline.c, a raytracing pipeline and DispatchRays: expected-pipeline.txt, from the same two
#         drivers. Its shader is made of the pipeline a first run hands out (SW_SHADER_DUMP), as an app's is
# none    vkrays and rays lifted on the null back end, and on the native host with SW_GPU_RAYS=0: they find no ray queries and say so
# oracle and native need a Vulkan driver with ray queries (Mesa's llvmpipe has them from 24.3 on), native the add-on
# (tools/build-native-gpu.sh), rays there target/dxil2spv (tools/setup-toolchain.sh dxil). What could not run is named in the last line; a run where neither ran is a FAIL.
# RAYS_PARTS=oracle,native,none chooses. Environment: MINGW, VULKAN_HEADERS (build.sh), SW_GPU_BACKEND, SW_GPU_NAME.
set -uo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd); cd "$root"
if ! command -v timeout > /dev/null; then timeout() { local s=${1%s}; shift; perl -e 'alarm shift; exec @ARGV or exit 127' "$s" "$@"; }; fi
d=out/vulkan; parts=${RAYS_PARTS:-oracle,native,none}; fail=0; ran=""; notrun=""
want() { case ",$parts," in *",$1,"*) return 0;; esac; return 1; }
result() { printf '%-6s %-10s %s%s\n' "$1" "$2" "$3" "${4:+ ($4)}"; [ "$3" = PASS ] || fail=1; }
skipped() { echo "$1: not run ($2)"; notrun="$notrun${notrun:+, }$1 ($2)"; }
lines() { grep "^$1: " | tr -d '\r'; }
nofr() { grep -v ' frames$'; }
dx=out/d3d12; dxwant=fixtures/d3d12/expected-rays.txt; expected=fixtures/vulkan/rays-expected.txt; addon=${PISCO_NATIVE_GPU:-target/native-gpu/pisco-native-gpu-$(node -p 'process.platform + "-" + process.arch').node}
fixtures/vulkan/build.sh $d > $d.build.log 2>&1 || { tail -5 $d.build.log; echo "the fixtures did not build ($d.build.log)"; echo FAIL; exit 1; }
if want oracle; then
  if [ ! -x $d/native/vkrays ]; then skipped oracle "no cc or no Vulkan loader"
  else
    timeout 60 $d/native/vkrays > $d/rays-oracle.txt 2> $d/rays-oracle.err; rc=$?; dev=$(sed -n 's/^\[vkrays\] device //p' $d/rays-oracle.err)
    if [ -z "$dev" ] || grep -q 'no ray queries' $d/rays-oracle.txt; then skipped oracle "${dev:-no Vulkan driver}${dev:+ has no ray queries}"
    elif [ $rc = 0 ] && cmp -s <(lines vkrays < $d/rays-oracle.txt) $expected; then result oracle vkrays PASS "$dev"; ran="$ran oracle"
    else result oracle vkrays FAIL "$dev: exit $rc, $d/rays-oracle.txt"; diff <(lines vkrays < $d/rays-oracle.txt) $expected | head -6; fi
  fi
fi
fixtures/d3d12/build.sh $dx > $dx.fixture.log 2>&1 || { tail -5 $dx.fixture.log; echo "the fixtures did not build ($dx.fixture.log)"; echo FAIL; exit 1; }
build_dx() { local p w; for p in rays pipeline; do w=$dx/$p/app.wasm
  if [ -f $w ] && [ $w -nt $dx/$p.exe ] && [ -z "$(find rt bases/windows-x64 tools/build-app.sh target/release/lifter -newer $w -print 2>/dev/null | head -1)" ]; then continue; fi
  env JOBS=${JOBS:-2} BASE=windows-x64 tools/build-app.sh $dx/$p.exe $dx/$p > $dx/build-$p.log 2>&1 || rm -f $w; done; }
build() { local p w; for p in "$@"; do w=$d/wasm-$p/app.wasm
  if [ -f $w ] && [ $w -nt $d/game/$p.exe ] && [ -z "$(find rt bases/windows-x64 tools/build-app.sh target/release/lifter -newer $w -print 2>/dev/null | head -1)" ]; then continue; fi
  env JOBS=${JOBS:-2} BASE=windows-x64 tools/build-app.sh $d/game/$p.exe $d/wasm-$p > $d/build-$p.log 2>&1 || rm -f $w; done; }
others="vkcopy vktriangle vkcompute vktextures vkdepth vkpush"
native=1; [ -f "$addon" ] || native=0
build vkrays & build_dx & wait; if want native && [ $native = 1 ]; then build vkcopy vktriangle vkcompute & build vktextures vkdepth vkpush & wait; fi
[ -f $d/wasm-vkrays/app.wasm ] || { echo "vkrays did not lift or compile: $d/build-vkrays.log"; echo FAIL; exit 1; }
for p in rays pipeline; do [ -f $dx/$p/app.wasm ] || { echo "$p did not lift or compile: $dx/build-$p.log"; echo FAIL; exit 1; }; done
play_dx() { local o=$1 p=$2; shift 2; env SW_CLOCK=16667 SW_STRICT=1 "$@" timeout 120 node web/run-node.mjs $dx/$p/app.wasm $dx/$p.exe > $o 2>&1; }
# play <file> <prog> [VAR=value...]
play() { local o=$1 p=$2; shift 2; env SW_CLOCK=16667 "$@" timeout 120 node web/run-node.mjs $d/wasm-$p/app.wasm $d/game/$p.exe $([ $p = vkrays ] || echo --frames 60) > $o 2>&1; }
if want native; then
  if [ $native = 0 ]; then skipped native "no $addon: tools/build-native-gpu.sh"
  elif ! command -v "${NAGA:-naga}" > /dev/null; then skipped native "no naga: tools/setup-toolchain.sh naga"
  else
    rm -rf $d/game/shaders; node tools/shader-prep.mjs $d/game/*.exe --out $d/game/shaders > $d/shader-prep.log 2>&1 || result native shaders FAIL "$(tail -1 $d/shader-prep.log)"
    play $d/rays-native.txt vkrays SW_GPU=native; rc=$?; dev=$(sed -n 's/^pisco: gpu: \(.*\); ray queries: .*/\1/p' $d/rays-native.txt)
    if grep -q '; ray queries: no$' $d/rays-native.txt; then skipped "native vkrays" "$dev has no ray queries"
    elif [ $rc = 0 ] && cmp -s <(lines vkrays < $d/rays-native.txt) $expected && grep -q '^pisco: gpu: .* 0 errors$' $d/rays-native.txt; then result native vkrays PASS "$dev"; ran="$ran native"
    else result native vkrays FAIL "exit $rc: $d/rays-native.txt"; diff <(lines vkrays < $d/rays-native.txt) $expected | head -6; fi
    ir=$d/rays-recipe; rm -rf $ir $d/rays-app $d/rays-image; mkdir -p $ir $d/rays-app; cp $d/game/vkrays.exe $d/rays-app/
    printf '# written by tests/gfx/rays.sh\nschema = 1\nname = "vkrays"\nfrom = "base/windows-x64:1"\n[[input]]\nid = "app"\nkind = "folder"\nfile = "../rays-app"\nbuilt_by = "fixtures/vulkan"\n[[extract]]\nkind = "folder"\ninput = "app"\napp = '"'"'C:\\vkrays'"'"'\n[run]\nexe = '"'"'C:\\vkrays\\vkrays.exe'"'"'\ndisplay = "320x240"\n[shaders]\ntranslate = ['"'"'C:\\vkrays\\vkrays.exe'"'"']\n' > $ir/recipe.toml
    if ! { cargo build -q --release -p pisco -p pisco-lifter && target/release/pisco build $ir --out $d/rays-image; } > $d/rays-image.log 2>&1; then result native image FAIL "pisco build: $(tail -1 $d/rays-image.log)"
    else
      env SW_CLOCK=16667 SW_GPU=native timeout 120 node web/run-node.mjs $d/rays-image > $d/rays-image.txt 2>&1; rc=$?
      if grep -q '; ray queries: no$' $d/rays-image.txt; then skipped "native image" "$dev has no ray queries"
      elif [ $rc = 0 ] && cmp -s <(lines vkrays < $d/rays-image.txt) $expected && grep -q '^pisco: gpu: .* 0 errors$' $d/rays-image.txt; then result native image PASS
      else result native image FAIL "exit $rc: $d/rays-image.txt"; diff <(lines vkrays < $d/rays-image.txt) $expected | head -6; fi
    fi
    if [ ! -x "${DXIL2SPV:-target/dxil2spv}" ]; then skipped "native rays" "no target/dxil2spv: tools/setup-toolchain.sh dxil"
    else
      rm -rf $dx/shaders; node tools/shader-prep.mjs $dx/rays.exe --out $dx/shaders > $dx/shader-prep.log 2>&1 || result native shaders FAIL "$(tail -1 $dx/shader-prep.log)"
      play_dx $dx/rays-native.txt rays SW_GPU=native; rc=$?
      if grep -q '; ray queries: no$' $dx/rays-native.txt; then skipped "native rays" "no ray queries"
      elif [ $rc = 0 ] && cmp -s <(lines rays < $dx/rays-native.txt) $dxwant && grep -q '^pisco: gpu: .* 0 errors$' $dx/rays-native.txt; then result native rays PASS "Direct3D 12"
      else result native rays FAIL "exit $rc: $dx/rays-native.txt"; diff <(lines rays < $dx/rays-native.txt) $dxwant | head -6; fi
      # (its shader three ways: translated as it runs; then by an add-on without the library beside it, which hands it out; then made of that)
      rm -rf $dx/shaders-pipeline $dx/shaders-dump $dx/addon-alone; mkdir -p $dx/shaders-pipeline $dx/addon-alone; cp "$addon" $dx/addon-alone/; alone=$PWD/$dx/addon-alone/$(basename "$addon")
      play_dx $dx/pipeline-now.txt pipeline SW_GPU=native SW_SHADERS=$dx/shaders-pipeline; now=$?
      play_dx $dx/pipeline-dump.txt pipeline SW_GPU=native PISCO_NATIVE_GPU="$alone" SW_SHADERS=$dx/shaders-pipeline SW_SHADER_DUMP=$dx/shaders-dump
      if grep -q '; ray queries: no$' $dx/pipeline-dump.txt; then skipped "native pipeline" "no ray queries"
      else
        if [ $now = 0 ] && cmp -s <(lines pipeline < $dx/pipeline-now.txt) fixtures/d3d12/expected-pipeline.txt && grep -q '^pisco: gpu: .* 0 errors$' $dx/pipeline-now.txt && grep -q 'translated at run time' $dx/pipeline-now.txt; then result native pipeline PASS "DispatchRays, translated as it runs"
        else result native pipeline FAIL "translated as it runs, exit $now: $dx/pipeline-now.txt"; diff <(lines pipeline < $dx/pipeline-now.txt) fixtures/d3d12/expected-pipeline.txt | head -6; fi
        node tools/shader-prep.mjs $dx/shaders-dump/*.rays --out $dx/shaders-pipeline > $dx/shader-prep-pipeline.log 2>&1 || result native shaders FAIL "$(grep failed $dx/shader-prep-pipeline.log | tail -1)"
        play_dx $dx/pipeline-native.txt pipeline SW_GPU=native PISCO_NATIVE_GPU="$alone" SW_SHADERS=$dx/shaders-pipeline; rc=$?
        if [ $rc = 0 ] && cmp -s <(lines pipeline < $dx/pipeline-native.txt) fixtures/d3d12/expected-pipeline.txt && grep -q '^pisco: gpu: .* 0 errors$' $dx/pipeline-native.txt; then result native pipeline PASS "DispatchRays, translated before"
        else result native pipeline FAIL "exit $rc: $dx/pipeline-native.txt"; diff <(lines pipeline < $dx/pipeline-native.txt) fixtures/d3d12/expected-pipeline.txt | head -6; fi
      fi
    fi
    for p in $others; do   # (at the same time: each is a few seconds of one thread)
      (play $d/native-host-$p.txt $p SW_GPU=native SW_SESSION=$([ -f fixtures/vulkan/sessions/$p.json ] && echo fixtures/vulkan/sessions/$p.json); echo $? > $d/native-host-$p.rc) &
    done; wait
    for p in $others; do
      if [ "$(cat $d/native-host-$p.rc)" = 0 ] && cmp -s <(lines $p < $d/native-host-$p.txt | nofr) <(lines $p < fixtures/vulkan/expected.txt | nofr) && ! grep -q 'WebGPU error' $d/native-host-$p.txt; then result native $p PASS
      else result native $p FAIL "exit $(cat $d/native-host-$p.rc): $d/native-host-$p.txt"; diff <(lines $p < $d/native-host-$p.txt | nofr) <(lines $p < fixtures/vulkan/expected.txt | nofr) | head -4; fi
    done
  fi
fi
if want none; then
  play $d/rays-null.txt vkrays; rc=$?; [ $rc = 0 ] && [ "$(lines vkrays < $d/rays-null.txt)" = 'vkrays: the device has no ray queries' ] && result none null PASS || result none null FAIL "exit $rc: $d/rays-null.txt"
  if [ $native = 1 ]; then play $d/rays-off.txt vkrays SW_GPU=native SW_GPU_RAYS=0; rc=$?; [ $rc = 0 ] && [ "$(lines vkrays < $d/rays-off.txt)" = 'vkrays: the device has no ray queries' ] && result none native PASS || result none native FAIL "exit $rc: $d/rays-off.txt"; fi
  play_dx $dx/rays-null.txt rays; rc=$?; [ $rc = 0 ] && [ "$(lines rays < $dx/rays-null.txt)" = 'rays: the device has no ray queries' ] && result none null-dx PASS || result none null-dx FAIL "exit $rc: $dx/rays-null.txt"
  play_dx $dx/pipeline-null.txt pipeline; rc=$?; [ $rc = 0 ] && [ "$(lines pipeline < $dx/pipeline-null.txt)" = 'pipeline: the device has no ray tracing' ] && result none pipeline PASS || result none pipeline FAIL "exit $rc: $dx/pipeline-null.txt"
  ran="$ran none"
fi
echo "rays: ran${ran:- nothing}${notrun:+; not run: $notrun}"
case "$ran" in *oracle*|*native*) ;; *) want oracle || want native || [ -n "$ran" ] || fail=1; if want oracle || want native; then fail=1; fi ;; esac
[ $fail = 0 ] && echo PASS || echo FAIL; exit $fail
