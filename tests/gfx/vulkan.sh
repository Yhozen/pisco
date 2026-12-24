#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/gfx/vulkan.sh: the Vulkan fixtures (fixtures/vulkan: vkcopy, vktriangle, vkcompute, vktextures, vkdepth,
# vkpush), built by fixtures/vulkan/build.sh (Windows programs, and the same C for this machine), then in three parts,
# each said per program as PASS or FAIL:
# oracle  the programs built for this machine, run with --save on its Vulkan loader's own driver (MoltenVK on a Mac,
#         say) and, when it is there, on Chrome's SwiftShader too (its ICD file: VULKAN_ICD2, by default the one in
#         Chrome's app on macOS or in /opt/google/chrome): what they print must be fixtures/vulkan/expected.txt on
#         each, and the first one's pictures go to out/oracle/vulkan/<name>.png. Each program must end with exit 0,
#         and the second ICD must be another device than the first (VK_DRIVER_FILES, which the loader prefers to
#         VK_ICD_FILENAMES, is set too). A loader without a driver of its own (a GitHub runner) leaves SwiftShader,
#         whose pictures are then the oracle's. Not run: vkcompute on llvmpipe (Mesa's), whose LLVM 15 takes 98 s of
#         processor time to compile the table of 2,560 rows (its lines are then the right ones).
#         VULKAN_RECORD=1 records expected.txt again from the first.
# node    the Windows programs lifted (BASE=windows-x64 tools/build-app.sh: vulkan-1.dll is rt/windows-x64's) and run
#         strict in Node (the null GPU back end): they must print what expected.txt says but the lines the null back
#         end cannot make, as tests/gfx/d3d11.sh drops them: checksums (the pictures and every image read back:
#         Node keeps no texels), items `<n>:<value>` (the compute shader's numbers and the texels sampled), sums,
#         and ` gpu `. What is left: the instance, the fences, buffer copies, fills and updates (they run on guest
#         memory there), and the frame counts.
# chrome  their SPIR-V made WGSL (tools/shader-prep.mjs over the exes; SHADER_PREP=<path> another), each played in
#         headless Chrome (WebGPU on SwiftShader): all they print must be expected.txt, checksums and pixels
#         included (but the frame count: they run with --frames 60), and end with exit 0; vktriangle, vktextures,
#         vkdepth and vkpush also run with a session (fixtures/vulkan/sessions/<name>.json), and the frame presented,
#         shot, is set against the oracle's picture (tools/oracle-wine/shot-compare.py): no pixel more than 2 levels
#         apart (its largest difference, not the share it prints rounded); where the oracle could not run there is no
#         picture, and only the lines are compared. No table of constants may be a local array
#         in the WGSL (docs/spec/shaders.md). The WGSL is made again each time: a
#         shader-prep that fails is a FAIL, not the last run's WGSL.
# VULKAN_PARTS=oracle,node,chrome chooses the parts (default all three; another name is an error). What could not run
# (no Vulkan loader, no Chrome, no spirv-opt) is named in the last line; a run where no part ran is a FAIL.
# Environment: MINGW (see build.sh), JOBS (compiles of each of the two programs built at a time, default 2), CHROME.
# VULKAN_WIDTH=wasm64 (tests/run.sh vulkanw64): node and chrome with the six built as wasm64 with the high heap
# (tools/build-app.sh WIDTH=wasm64 HIGH_HEAP=1), so that the memory they allocate, the GPU ring and the fences sit
# above 4 GiB: what they print and draw must be the same, and Node's GPU trace must show each one's buffers' guest
# memory above 4 GiB.
set -uo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd); cd "$root"
if ! command -v timeout > /dev/null; then timeout() { local s=${1%s}; shift; perl -e 'alarm shift; exec @ARGV or exit 127' "$s" "$@"; }; fi
d=out/vulkan; o=out/oracle/vulkan; fail=0
progs="vkcopy vktriangle vkcompute vktextures vkdepth vkpush"; drawn="vktriangle vktextures vkdepth vkpush"   # (drawn: a picture with --save)
parts=${VULKAN_PARTS:-oracle,node,chrome}
want() { case ",$parts," in *",$1,"*) return 0;; esac; return 1; }
for x in ${parts//,/ }; do case $x in oracle|node|chrome) ;; *) echo "VULKAN_PARTS: no part $x (oracle, node, chrome)"; echo FAIL; exit 1;; esac; done
passed=""; notrun=""   # "<part> <n of 6>" and what did not run, for the last line
width=${VULKAN_WIDTH:-wasm32}; ww=wasm; x=; build=   # (the wasm32 build's folders and files keep their names)
case $width in wasm32) ;; wasm64) ww=wasm64; x=-wasm64; build="WIDTH=wasm64 HIGH_HEAP=1" ;; *) echo "VULKAN_WIDTH: wasm32 or wasm64, not $width"; echo FAIL; exit 1;; esac
# result <part> <prog> PASS|FAIL [why]
result() { printf '%-6s %-10s %s%s\n' "$1" "$2" "$3" "${4:+ ($4)}"; [ "$3" = PASS ] || fail=1; }
tally() { passed="$passed${passed:+, }$1 $2/${3:-6}"; }
skipped() { echo "$1: not run ($2)"; notrun="$notrun${notrun:+, }$1 ($2)"; }
lines() { grep "^$1: " | tr -d '\r'; }   # a program's lines
nofr() { grep -v ' frames$'; }
# same <output> <prog> [filter]: the program's lines in the output, through the filter, are expected.txt's (which has some)
same() { local f=${3:-cat}; [ -n "$(lines $2 < fixtures/vulkan/expected.txt)" ] && cmp -s <(lines $2 < "$1" | $f) <(lines $2 < fixtures/vulkan/expected.txt | $f); }

rm -rf $d/native; mkdir -p $d $o   # (the native programs: build.sh makes them each time, or none)
fixtures/vulkan/build.sh $d > $d.build.log 2>&1 || { tail -5 $d.build.log; echo "the fixtures did not build ($d.build.log)"; echo FAIL; exit 1; }

# oracle: the same C on this machine's Vulkan, on each ICD
if want oracle; then
  pictures=0
  if [ ! -x $d/native/vkcopy ]; then skipped oracle "no cc or no Vulkan loader: $d.build.log"
  else
    icd2=${VULKAN_ICD2:-}
    if [ -z "$icd2" ]; then
      for f in "/Applications/Google Chrome.app/Contents/Frameworks/Google Chrome Framework.framework/Versions/Current/Libraries/vk_swiftshader_icd.json" \
               /opt/google/chrome/vk_swiftshader_icd.json; do [ -f "$f" ] && { icd2=$f; break; }; done
    fi
    n=0; first=1; device0=""
    for icd in default "$icd2"; do
      [ -n "$icd" ] || continue
      run=$o/run-$n; rm -rf "$run"; mkdir -p "$run"
      of=6
      for p in $progs; do
        if [ $p = vkcompute ] && grep -q '^\[vkcopy\] device llvmpipe' "$run/err.txt"; then of=5; skipped "vkcompute on llvmpipe" "its compiler takes minutes"; continue; fi
        # (VK_DRIVER_FILES too: the loader takes it before VK_ICD_FILENAMES, and one left in the environment would
        # run the first driver again)
        if [ "$icd" = default ]; then (cd "$run" && timeout 120 "$root/$d/native/$p" --save) >> "$run/got.txt" 2>> "$run/err.txt"
        else (cd "$run" && VK_DRIVER_FILES="$icd" VK_ICD_FILENAMES="$icd" timeout 120 "$root/$d/native/$p" --save) >> "$run/got.txt" 2>> "$run/err.txt"; fi
        echo "$p $?" >> "$run/exit.txt"
      done
      device=$(sed -n 's/^\[vkcopy\] device //p' "$run/err.txt" | head -1)
      # (-9: VK_ERROR_INCOMPATIBLE_DRIVER, the loader found no driver)
      if [ "$icd" = default ] && [ -z "$device" ] && grep -q -e '^vkcopy: vkCreateInstance failed: -9' -e '^vkcopy: no physical device' "$run/got.txt"; then
        skipped "oracle on a driver of this machine's own" "the Vulkan loader has none"; continue; fi
      if [ $first = 1 ]; then
        device0=$device
        cp "$run/got.txt" $o/got.txt; rm -f $o/*.png; mv "$run"/*.png $o/ 2>/dev/null
        if [ "${VULKAN_RECORD:-0}" = 1 ]; then cp $o/got.txt fixtures/vulkan/expected.txt; echo "recorded fixtures/vulkan/expected.txt ($device)"; fi
      fi
      ok=0; pictures=1
      for p in $progs; do
        [ $of = 5 ] && [ $p = vkcompute ] && continue
        rc=$(sed -n "s/^$p //p" "$run/exit.txt")
        if [ $first = 0 ] && [ -n "$device" ] && [ "$device" = "$device0" ]; then result oracle $p FAIL "$icd: the first device again, $device"
        elif [ "$rc" != 0 ]; then result oracle $p FAIL "$device: exit $rc, $run/err.txt"
        elif [ $first = 1 ] && case " $drawn " in *" $p "*) [ ! -f $o/$p.png ];; *) false;; esac; then result oracle $p FAIL "$device: no picture $o/$p.png"
        elif same "$run/got.txt" $p; then result oracle $p PASS "$device"; ok=$((ok + 1))
        else result oracle $p FAIL "$device: $run/got.txt"; diff <(lines $p < "$run/got.txt") <(lines $p < fixtures/vulkan/expected.txt) | head -4; fi
      done
      name=${device%%,*}; tally "oracle on ${name%% (*}" $ok $of
      n=$((n + 1)); first=0
    done
  fi
fi

# node: lifted, strict, on the null GPU back end
drop() { grep -v -e checksum -e '[0-9]:-\{0,1\}[0-9]' -e sum -e ' gpu '; }
build() {   # program...
  local p w
  for p in "$@"; do
    w=$d/$ww-$p/app.wasm
    if [ -f $w ] && [ $w -nt $d/game/$p.exe ] && [ -z "$(find rt bases/windows-x64 tools/build-app.sh target/release/lifter -newer $w -print 2>/dev/null | head -1)" ]; then continue; fi
    env JOBS=${JOBS:-2} BASE=windows-x64 $build tools/build-app.sh $d/game/$p.exe $d/$ww-$p > $d/build$x-$p.log 2>&1 || rm -f $w
  done
}
if want node || want chrome; then
  build vkcopy vktriangle vkcompute & build vktextures vkdepth vkpush & wait   # (two at a time: each compiles the whole runtime)
fi
if want node; then
  ok=0
  for p in $progs; do
    [ -f $d/$ww-$p/app.wasm ] || { result node $p FAIL "did not lift or compile: $d/build$x-$p.log"; continue; }
    SW_GPU_TRACE=$d/node$x-$p.trace SW_STRICT=1 SW_CLOCK=16667 timeout 300 node web/run-node.mjs $d/$ww-$p/app.wasm $d/game/$p.exe > $d/node$x-$p.txt 2>&1; rc=$?
    if [ $rc = 0 ] && same $d/node$x-$p.txt $p drop; then result node $p PASS; ok=$((ok + 1))
    else result node $p FAIL "exit $rc: $d/node$x-$p.txt"; diff <(lines $p < $d/node$x-$p.txt | drop) <(lines $p < fixtures/vulkan/expected.txt | drop) | head -4; grep -v "^$p: " $d/node$x-$p.txt | tail -2; fi
    # (wasm64 with the high heap: the trace's resources with guest memory are above 4 GiB, 9 hex digits or more)
    if [ "$width" = wasm64 ] && [ $rc = 0 ] && ! { grep -q ' backing 0x[0-9a-f]\{9,\}$' $d/node$x-$p.trace && ! grep -q ' backing 0x[0-9a-f]\{1,8\}$' $d/node$x-$p.trace; }; then
      result node $p FAIL "a buffer's guest memory below 4 GiB, or none: $d/node$x-$p.trace"; ok=$((ok - 1))
    fi
  done
  tally node $ok
fi

# chrome: WGSL from the exes' SPIR-V, WebGPU on SwiftShader
if want chrome; then
  prep=${SHADER_PREP:-tools/shader-prep.mjs}
  chrome=${CHROME:-}; [ -n "$chrome" ] || { [ "$(uname)" = Darwin ] && chrome="/Applications/Google Chrome.app/Contents/MacOS/Google Chrome" || chrome=google-chrome; }
  if [ ! -x "$chrome" ] && ! command -v "$chrome" > /dev/null; then skipped chrome "no $chrome"
  elif ! command -v "${NAGA:-naga}" > /dev/null; then skipped chrome "no naga: tools/setup-toolchain.sh naga"
  elif ! command -v "${SPIRV_OPT:-spirv-opt}" > /dev/null && ! ls "${TOOLS:-$HOME/tools}"/spirv-tools-*/bin/spirv-opt > /dev/null 2>&1; then skipped chrome "no spirv-opt: tools/setup-toolchain.sh spirv"
  else
    # (made again each time: a shader-prep that fails must not leave the last run's WGSL to be played)
    rm -rf $d/game/shaders
    node "$prep" $d/game/*.exe --out $d/game/shaders > $d/shader-prep.log 2>&1 || result chrome shaders FAIL "shader-prep failed: $d/shader-prep.log: $(tail -1 $d/shader-prep.log)"
    # (a table of constants is a constant of the module, never glslang's local array, filled again for each read)
    if grep -l indexable $d/game/shaders/*.wgsl > $d/tables.log || ! grep -q '^fn pisco_table_[0-9]*_at' $d/game/shaders/*.wgsl; then result chrome shaders FAIL "a table of constants is a local array, or the large one is not there: $d/tables.log"; fi
    ok=0
    for p in $progs; do
      [ -f $d/$ww-$p/app.wasm ] || { result chrome $p FAIL "did not lift or compile: $d/build$x-$p.log"; continue; }
      case $p in
        vktriangle|vktextures|vkdepth|vkpush)
          rm -f $d/$ww-$p/shots/$p.png
          CHROME="$chrome" SW_SESSION=fixtures/vulkan/sessions/$p.json SW_CLOCK=16667 TIMEOUT=240 timeout 300 node tools/run-chrome.mjs $d/$ww-$p/app.wasm $d/game/$p.exe --frames 60 --save > $d/chrome$x-$p.txt 2>&1; rc=$?
          [ $rc = 0 ] || { result chrome $p FAIL "exit $rc: $d/chrome$x-$p.txt"; continue; }
          if ! same $d/chrome$x-$p.txt $p nofr; then
            result chrome $p FAIL "prints otherwise: $d/chrome$x-$p.txt"; diff <(lines $p < $d/chrome$x-$p.txt | nofr) <(lines $p < fixtures/vulkan/expected.txt | nofr) | head -4; continue
          fi
          [ -f $d/$ww-$p/shots/$p.png ] || { result chrome $p FAIL "no shot: $d/chrome$x-$p.txt"; continue; }
          if want oracle && [ $pictures = 0 ]; then result chrome $p PASS "prints expected.txt's lines; its shot not compared, as no oracle ran"; ok=$((ok + 1)); continue; fi
          [ -f $o/$p.png ] || { result chrome $p FAIL "no oracle picture $o/$p.png (VULKAN_PARTS=oracle first)"; continue; }
          line=$(python3 tools/oracle-wine/shot-compare.py $d/$ww-$p/shots/$p.png $o/$p.png --threshold 2 --diff $d/$p$x-diff.png | tail -1)
          # (the largest difference: the share is printed rounded to 0.01 %, and 3 pixels of 76800 are 0.00 %)
          largest=$(echo "$line" | awk '{print $6}')
          if [ -n "$largest" ] && [ "$largest" -le 2 ]; then result chrome $p PASS "prints the oracle's lines; its shot is the oracle's picture"; ok=$((ok + 1))
          else result chrome $p FAIL "the shot against the oracle's picture: $(echo $line) (mean R G B, share over 2, largest): $d/$p$x-diff.png"; fi ;;
        *)
          CHROME="$chrome" SW_CLOCK=16667 TIMEOUT=240 timeout 300 node tools/run-chrome.mjs $d/$ww-$p/app.wasm $d/game/$p.exe > $d/chrome$x-$p.txt 2>&1; rc=$?
          if [ $rc != 0 ]; then result chrome $p FAIL "exit $rc: $d/chrome$x-$p.txt"
          elif same $d/chrome$x-$p.txt $p; then result chrome $p PASS; ok=$((ok + 1))
          else result chrome $p FAIL "prints otherwise: $d/chrome$x-$p.txt"; diff <(lines $p < $d/chrome$x-$p.txt) <(lines $p < fixtures/vulkan/expected.txt) | head -4; fi ;;
      esac
    done
    tally chrome $ok
  fi
fi
echo "vulkan ($width): passed ${passed:-nothing (no part ran)}${notrun:+; not run: $notrun}"
[ -n "$passed" ] || fail=1
[ $fail = 0 ] && echo PASS || echo FAIL; exit $fail
