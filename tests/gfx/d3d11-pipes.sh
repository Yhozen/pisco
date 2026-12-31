#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/gfx/d3d11-pipes.sh: a Direct3D 11 program that keeps meeting new pipeline states, as a game does while it
# plays (docs/rendering.md#pipelines), on fixtures/d3d11-pipes: a program of our own for both widths, with shaders
# it writes itself (no game file, no shader compiler, no Wine). Run with --pipelines 400 --new 20: 400 pipelines of
# WebGPU (200 pipeline states of Direct3D 11, each drawn with two topologies), 20 new in each of 30 frames.
# fixtures/d3d11-pipes/build.sh builds it, tools/build-app.sh lifts pipes64.exe on base/windows-x64 and pipes32.exe
# on base/windows-x86. Each part is said as PASS or FAIL:
# node    both, strict, in Node (the null GPU back end): exit 0, the lines of fixtures/d3d11-pipes/expected.txt
#         without the GPU's (" gpu "), its 104 shaders translated at run time, and the null back end's count: 400
#         different pipelines drawn with, and the 4 vertex and 100 pixel shaders it was told of as they were made
#         (GPU_R_SHADER_MADE).
# chrome  both in headless Chrome (WebGPU): all of expected.txt's lines (the frame's checksum and 8 cells), no WebGPU
#         error, and the back end's counters: 400 pipelines made, most of them asked for ahead of their draws (a
#         list's pipelines asked for together when a draw meets one not made), none failed, no draw skipped; each of
#         the 100 pixel shaders compiled ahead on a guessed pipeline as it was made, or passed over (drawn with
#         before its turn), none failed (how many were compiled ahead is said: it depends on timing).
#         Then the 64-bit one three times more:
#         - a second run (the page's storage kept): the 400 pipelines of the first in the record (PIPELINES= writes
#           it out), warmed up from it at the start (how many of them by the end is said), its 104 shaders from the
#           page's store (none translated again), its 100 pixel shaders passed over by foresight (the record
#           has pipelines of them), the same picture;
#         - a third in that profile, the page's store of shaders emptied and the record kept, as after a change of the
#           translator: the 104 shaders translated again, each recorded pipeline made once the app has made its shaders, or drawn with before
#           though the record names them (the warm-up has no translation of most when it comes to them), the same picture;
#         - as an image `pisco build` made, in a new profile: its recipe ships that record (`[shaders] pipelines`) and
#           says `pipeline_wait = 5`: the page reads both from the image. The record's pipelines are passed over (the
#           image has no translations of the shaders: the program makes them at run time), draws whose pipeline is
#           not made 5 ms after the last frame are skipped (the count is said), and the program ends as it should
#           (the picture is not compared: what is skipped depends on timing). With --queries: an occlusion query
#           around each frame's last draw, whose pipeline is new: none may see nothing, as a skipped draw counts as
#           seen (a game that reads 0 stops drawing the thing itself).
#         Before the last, one run with 1,200 pipelines of 300 pixel shaders, --apart: a shader's next pipeline comes 300
#         pipelines after the last, when its module was let go (web/gpu/pipelines.js, KeptModules: 128 are kept). Every
#         cell has its pipeline's colour, no pipeline failed, no draw was skipped, and at least 400 modules were made
#         again (how many the browser had freed by the end is said).
#         With GPU=host the machine's own GPU draws; the numbers (waits, the longest gap between frames) are said,
#         not checked.
# D3D11PIPES_PARTS=node,chrome chooses the parts (default both). A run where no part ran is a FAIL.
# Environment: MINGW (see build.sh), JOBS (compiles, default 2), CHROME, GPU.
set -uo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd); cd "$root"
if ! command -v timeout > /dev/null; then timeout() { local s=${1%s}; shift; perl -e 'alarm shift; exec @ARGV or exit 127' "$s" "$@"; }; fi
d=out/d3d11-pipes; fail=0; ran=0; want=fixtures/d3d11-pipes/expected.txt; args=(--pipelines 400 --new 20)
parts=${D3D11PIPES_PARTS:-node,chrome}
has() { case ",$parts," in *",$1,"*) return 0;; esac; return 1; }
for x in ${parts//,/ }; do case $x in node|chrome) ;; *) echo "D3D11PIPES_PARTS: no part $x (node, chrome)"; echo FAIL; exit 1;; esac; done
result() { printf '%-6s %-12s %s%s\n' "$1" "$2" "$3" "${4:+ ($4)}"; [ "$3" = PASS ] || fail=1; }
mkdir -p $d; rm -rf $d/shaders   # (its shaders are translated at run time: none beside it, nor a record)
fixtures/d3d11-pipes/build.sh $d > $d.fixture.log 2>&1 || { tail -5 $d.fixture.log; echo "the fixture did not build ($d.fixture.log)"; echo FAIL; exit 1; }
for w in 64:windows-x64 32:windows-x86; do
  n=${w%%:*}; app=$d/app$n/app.wasm
  if [ ! -f $app ] || [ ! $app -nt $d/pipes$n.exe ] || [ -n "$(find rt bases/${w##*:} tools/build-app.sh target/release/lifter -newer $app -print 2>/dev/null | head -1)" ]; then
    env JOBS=${JOBS:-2} BASE=${w##*:} tools/build-app.sh $d/pipes$n.exe $d/app$n > $d/build$n.log 2>&1 || { tail -5 $d/build$n.log; echo "pipes$n.exe did not lift or compile ($d/build$n.log)"; echo FAIL; exit 1; }
  fi
done
lines() { grep '^pipes: ' "$1" | tr -d '\r'; }
# foresight's counters: pixel shaders compiled ahead, of how many; then drawn with; passed over (failed: none, or nothing)
foresight() { grep '^gpu pipelines:' "$1" | grep -v 'foresight: .*failed' | sed -n 's/.*foresight: \([0-9]*\) of \([0-9]*\) pixel shaders compiled ahead (\([0-9]*\) then drawn with), \([0-9]*\) passed over.*/\1 \2 \3 \4/p' | head -1; }
f() { echo "$fore" | cut -d' ' -f$1; }
# the back end's counters, from its line at the end ("gpu pipelines: ..."): one by its words
count() { sed -n "s/^gpu pipelines:.*[ (]\([0-9][0-9]*\) $2.*/\1/p" "$1" | head -1; }

if has node; then
  for n in 64 32; do
    o=$d/node$n.txt
    SW_STRICT=1 SW_CLOCK=16667 timeout 300 node web/run-node.mjs $d/app$n/app.wasm $d/pipes$n.exe "${args[@]}" > $o 2>&1; rc=$?
    t=$(grep -c 'translated at run time' $o)
    if [ $rc != 0 ]; then result node pipes$n FAIL "exit $rc: $o"
    elif ! cmp -s <(lines $o | grep -v ' gpu ') <(grep -v ' gpu ' $want); then result node pipes$n FAIL "prints otherwise than $want: $o"; diff <(lines $o | grep -v ' gpu ') <(grep -v ' gpu ' $want) | head -4
    elif [ "$t" != 104 ] || grep -q 'no translation' $o; then result node pipes$n FAIL "$t of its 104 shaders translated at run time: $o"
    elif ! grep -q '^pisco: gpu pipelines (null back end): 400 different pipelines drawn with; 4 vertex and 100 pixel shaders made before their pipelines$' $o; then result node pipes$n FAIL "the null back end's count: $(grep 'gpu pipelines' $o | head -1) ($o)"
    else result node pipes$n PASS "$(lines $o | grep -vc ' gpu ') lines, 104 shaders translated at run time, 400 different pipelines drawn with, 104 shaders told of when made"; fi
  done
  ran=1
fi

if has chrome; then
  chrome=${CHROME:-}; [ -n "$chrome" ] || { [ "$(uname)" = Darwin ] && chrome="/Applications/Google Chrome.app/Contents/MacOS/Google Chrome" || chrome=google-chrome; }
  if [ ! -x "$chrome" ] && ! command -v "$chrome" > /dev/null; then echo "chrome: skipped (no $chrome)"
  else
    refused() { grep -e '^gpu: WebGPU error' -e 'no translation' -e '^gpu: pipeline ' -e '^page exception' "$1" | head -1 | cut -c1-200; }
    # (the 64-bit one in a profile of its own, kept for the two runs after it: the page's storage, OPFS and the Cache API)
    prof=$d/profile; rm -rf $prof; port=$((8000 + RANDOM % 1000))
    run() { local n=$1; shift; env CHROME="$chrome" SW_STRICT=1 SW_CLOCK=16667 TIMEOUT=240 "$@" timeout 300 node tools/run-chrome.mjs $d/app$n/app.wasm $d/pipes$n.exe "${args[@]}"; }
    for n in 64 32; do
      o=$d/chrome$n.txt
      if [ $n = 64 ]; then run $n CHROME_PROFILE=$prof PORT=$port > $o 2>&1; else run $n > $o 2>&1; fi; rc=$?
      made=$(count $o made); ahead=$(count $o 'ahead of'); skipped=$(count $o 'draws skipped'); fore=$(foresight $o)
      if [ $rc != 0 ]; then result chrome pipes$n FAIL "exit $rc: $o"
      elif [ -n "$(refused $o)" ]; then result chrome pipes$n FAIL "WebGPU refused something: $(refused $o)"
      elif ! cmp -s <(lines $o) $want; then result chrome pipes$n FAIL "prints otherwise than $want: $o"; diff <(lines $o) $want | head -4
      elif [ "$made" != 400 ] || [ "${ahead:-0}" -lt 200 ] || [ "$skipped" != 0 ] || grep -q '^gpu pipelines: .* failed' $o; then result chrome pipes$n FAIL "the counters: $(grep '^gpu pipelines' $o | cut -c1-200) ($o)"
      elif [ -z "$fore" ] || [ "$(f 2)" != 100 ] || [ $(($(f 1) + $(f 4))) != 100 ]; then result chrome pipes$n FAIL "foresight: $(grep -o 'foresight: .*' $o | tail -1) ($o)"
      else result chrome pipes$n PASS "the picture; 400 pipelines made, $ahead ahead of their draws; $(sed -n 's/^gpu pipelines: .*), \([0-9]* waits of [0-9]* ms\).*the longest gap \([0-9]* ms\).*/\1, the longest gap between frames \2/p' $o); foresight: $(f 1) of the 100 pixel shaders compiled ahead ($(f 3) then drawn with)"; fi
    done
    o=$d/chrome-again.txt; run 64 CHROME_PROFILE=$prof PORT=$port PIPELINES=$d/pipelines.txt > $o 2>&1; rc=$?
    rec=$(grep -c '^[0-9]* [0-9]* {' $d/pipelines.txt 2>/dev/null); warm=$(sed -n 's/^gpu pipelines: .*warm-up: \([0-9]*\) of \([0-9]*\) recorded made.*, \([0-9]*\) drawn with before.*/\1+\3 of \2/p' $o)
    stored=$(count $o "from the page's store"); translated=$(count $o 'shaders translated here'); fore=$(foresight $o)
    if [ $rc != 0 ]; then result chrome again FAIL "exit $rc: $o"
    elif [ -n "$(refused $o)" ]; then result chrome again FAIL "WebGPU refused something: $(refused $o)"
    elif ! cmp -s <(lines $o) $want; then result chrome again FAIL "prints otherwise than $want: $o"; diff <(lines $o) $want | head -4
    elif [ "$rec" != 400 ] || [ "${warm##* of }" != 400 ] || [ "$((${warm%% *}))" = 0 ]; then result chrome again FAIL "the record: ${rec:-no} pipelines in it ($d/pipelines.txt), the warm-up: ${warm:-not said} ($o)"
    elif [ "$stored" != 104 ] || [ "$translated" != 0 ]; then result chrome again FAIL "$stored shaders from the page's store, $translated translated again ($o)"
    elif [ "$fore" != "0 100 0 100" ]; then result chrome again FAIL "foresight: $(grep -o 'foresight: .*' $o | tail -1), not all 100 pixel shaders passed over for the record's pipelines ($o)"
    else result chrome again PASS "the picture; the record's 400 pipelines warmed up (${warm% of *} of them made or drawn with first by the end), 104 shaders from the page's store"; fi
    # the page's store of translations emptied, the record kept: what a player has after an update of the translator
    o=$d/chrome-emptied.txt; stores=$(find $prof -type d -name CacheStorage -prune | wc -l | tr -d ' '); find $prof -type d -name CacheStorage -prune -exec rm -rf {} +
    run 64 CHROME_PROFILE=$prof PORT=$port > $o 2>&1; rc=$?
    warm=$(sed -n 's/^gpu pipelines: .*warm-up: \([0-9]*\) of \([0-9]*\) recorded made.*, \([0-9]*\) drawn with before.*/\1+\3 of \2/p' $o)
    late=$(sed -n 's/^gpu pipelines: .* \([0-9]*\) once the app had made their shaders.*/\1/p' $o)
    stored=$(count $o "from the page's store"); translated=$(count $o 'shaders translated here'); fore=$(foresight $o)
    if [ $rc != 0 ]; then result chrome emptied FAIL "exit $rc: $o"
    elif [ -n "$(refused $o)" ]; then result chrome emptied FAIL "WebGPU refused something: $(refused $o)"
    elif ! cmp -s <(lines $o) $want; then result chrome emptied FAIL "prints otherwise than $want: $o"; diff <(lines $o) $want | head -4
    elif [ "$stores" = 0 ] || [ "$stored" != 0 ] || [ "$translated" != 104 ]; then result chrome emptied FAIL "$stores stores emptied; $stored shaders from the page's store, $translated translated again ($o)"
    elif [ "${warm##* of }" != 400 ]; then result chrome emptied FAIL "the record was not kept: the warm-up: ${warm:-not said} ($o)"
    elif [ "$fore" != "0 100 0 100" ]; then result chrome emptied FAIL "foresight: $(grep -o 'foresight: .*' $o | tail -1), not all 100 pixel shaders passed over for the record's pipelines ($o)"
    elif [ $((${warm% of *})) != 400 ] || [ "${late:-0}" = 0 ]; then result chrome emptied FAIL "the warm-up: $warm, ${late:-none} once the app had made their shaders: not all 400 made or drawn with first ($o)"
    else result chrome emptied PASS "the picture; the record's 400 pipelines without their translations: 104 shaders translated again, the warm-up ${warm% of *} made or drawn with first, $late of them once the app had made their shaders"; fi
    o=$d/chrome-apart.txt
    env CHROME="$chrome" SW_STRICT=1 SW_CLOCK=16667 TIMEOUT=240 timeout 300 node tools/run-chrome.mjs $d/app64/app.wasm $d/pipes64.exe --pipelines 1200 --new 60 --apart > $o 2>&1; rc=$?
    made=$(count $o made); again=$(count $o 'once more'); skipped=$(count $o 'draws skipped')
    if [ $rc != 0 ]; then result chrome apart FAIL "exit $rc: $o"
    elif [ -n "$(refused $o)" ]; then result chrome apart FAIL "WebGPU refused something: $(refused $o)"
    elif ! grep -q "^pipes: gpu 300 of 300 cells have their pipeline's colour" $o; then result chrome apart FAIL "$(grep "their pipeline's colour" $o || echo 'no picture') ($o)"
    elif [ "$made" != 1200 ] || [ "$skipped" != 0 ] || [ "${again:-0}" -lt 400 ] || grep -q '^gpu pipelines: .* failed' $o; then result chrome apart FAIL "the counters: $(grep '^gpu pipelines' $o | cut -c1-260) ($o)"
    else result chrome apart PASS "the picture; 1200 pipelines of 300 pixel shaders, $(count $o 'shader modules') modules made, $again of them once more after they were let go, $(count $o "let go and freed") freed by the end"; fi
    # the image: the record of the run before, and a frame's time for pipelines, from its recipe
    o=$d/chrome-image.txt; ir=$d/image-recipe; rm -rf $ir $d/image-app $d/image; mkdir -p $ir $d/image-app
    cp $d/pipes64.exe $d/image-app/; cp $d/pipelines.txt $ir/pipelines.txt 2> /dev/null
    printf '# written by tests/gfx/d3d11-pipes.sh\nschema = 1\nname = "pipes"\nfrom = "base/windows-x64:1"\n[[input]]\nid = "app"\nkind = "folder"\nfile = "../image-app"\nbuilt_by = "fixtures/d3d11-pipes"\n[[extract]]\nkind = "folder"\ninput = "app"\napp = '"'"'C:\\pipes'"'"'\n[run]\nexe = '"'"'C:\\pipes\\pipes64.exe'"'"'\ndisplay = "320x240"\n[shaders]\npipelines = "pipelines.txt"\npipeline_wait = 5\n' > $ir/recipe.toml
    if ! target/release/pisco build $ir --out $d/image > $d/image-build.log 2>&1; then result chrome image FAIL "pisco build: $(tail -1 $d/image-build.log) ($d/image-build.log)"
    else
      env CHROME="$chrome" SW_STRICT=1 SW_CLOCK=16667 TIMEOUT=240 CHROME_PROFILE=$d/profile2 PORT=$((port + 1)) timeout 300 node tools/run-chrome.mjs $d/image "${args[@]}" --queries > $o 2>&1; rc=$?
      skipped=$(count $o 'draws skipped'); read=$(sed -n "s/^gpu: warm-up: .* of the record's \([0-9]*\) pipelines made.*/\1/p" $o)
      if [ $rc != 0 ] || ! grep -q '^pipes: done' $o; then result chrome image FAIL "exit $rc: $o"
      elif [ -n "$(refused $o)" ]; then result chrome image FAIL "WebGPU refused something: $(refused $o)"
      elif ! grep -q '^gpu: a draw whose pipeline is not made is waited for until 5 ms after the last frame' $o || [ -z "$skipped" ]; then result chrome image FAIL "the image's pipeline_wait not used, or no count of skipped draws ($o)"
      elif ! grep -q '^pipes: gpu 0 of 30 occlusion queries saw nothing' $o; then result chrome image FAIL "a skipped draw in an occlusion query must count as seen: $(grep 'occlusion queries' $o | head -1) ($o)"
      elif [ "$read" != 400 ]; then result chrome image FAIL "the image's record not read: $(grep '^gpu: warm-up' $o | head -1) ($o)"
      else result chrome image PASS "its record of $read pipelines read (the warm-up: $(sed -n 's/^gpu: warm-up: .* s, //p' $o)), pipeline_wait 5: $skipped of 6900 draws skipped, none of its 30 occlusion queries saw nothing"; fi
    fi
    rm -rf $d/profile2 $d/image-app
    rm -rf $prof
    ran=1
  fi
fi
[ $ran = 1 ] || { echo "no part ran"; fail=1; }
[ $fail = 0 ] && echo PASS || echo FAIL; exit $fail
