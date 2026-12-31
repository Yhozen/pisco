#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/gfx/opengl64.sh: rt/windows-x64/opengl32.c on fixtures/opengl64's scene, a 64-bit OpenGL program of our own that draws
# with GLSL shaders: no game files. Two windows, vertices from memory and from buffer objects, 2D textures, a framebuffer object with
# a depth buffer, blending, the depth test, culling, the scissor. Built by fixtures/opengl64/build.sh and lifted
# (tools/build-app.sh), then, each said as PASS or FAIL:
# node    strict in Node (the null GPU back end), the scene and --more: exit 0, its lines printed, every record consistent. Then with
#         --mistake, not strict: what a shader with a mistake, a program that does not link, a draw too large and calls with wrong
#         arguments are told.
# chrome  in headless Chrome (WebGPU on SwiftShader), plain and with scale=2 (docs/rendering.md), at the same time: exit 0, no WebGPU
#         error, no draw left out, and the lines of fixtures/opengl64/expected.txt: every pixel the scene reads back is the
#         one OpenGL's rules give (worked out by hand in the fixture), whichever way up a target is drawn. Then the same with --more
#         and expected-more.txt: two contexts in turn and on two threads, a depth range turned over, textures without alpha, textures
#         given pixels and drawn into, mipmaps given and made, large draws, programs linked again, 80 windows, and what GLSL's
#         expressions mean: a table of statements, each a program that draws green when its result is the one GLSL gives.
# OPENGL64_PARTS=node,chrome chooses the parts (default both). A run where no part ran is a FAIL.
# Environment: MINGW (see build.sh), JOBS (compiles, default 2), CHROME, GPU=host for the computer's own graphics card (tools/run-chrome.mjs).
set -uo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd); cd "$root"
if ! command -v timeout > /dev/null; then timeout() { local s=${1%s}; shift; perl -e 'alarm shift; exec @ARGV or exit 127' "$s" "$@"; }; fi
d=out/opengl64; fail=0; passed=""; exe=$d/opengl64scene.exe; w=$d/wasm/app.wasm; texts=fixtures/opengl64
parts=${OPENGL64_PARTS:-node,chrome}
want() { case ",$parts," in *",$1,"*) return 0;; esac; return 1; }
for x in ${parts//,/ }; do case $x in node|chrome) ;; *) echo "OPENGL64_PARTS: no part $x (node, chrome)"; echo FAIL; exit 1;; esac; done
result() { printf '%-6s %-10s %s%s\n' "$1" "$2" "$3" "${4:+ ($4)}"; [ "$3" = PASS ] || fail=1; }
mkdir -p $d
fixtures/opengl64/build.sh $d > $d.fixture.log 2>&1 || { tail -5 $d.fixture.log; echo "the fixture did not build ($d.fixture.log)"; echo FAIL; exit 1; }
if [ ! -f $w ] || [ ! $w -nt $exe ] || [ -n "$(find rt bases/windows-x64 tools/build-app.sh target/release/lifter -newer $w -print 2>/dev/null | head -1)" ]; then
  env BASE=windows-x64 JOBS=${JOBS:-2} tools/build-app.sh $exe $d/wasm > $d.build.log 2>&1 || { tail -5 $d.build.log; echo "the fixture did not lift or compile ($d.build.log)"; echo FAIL; exit 1; }
fi
printed() { grep '^opengl64: ' "$1" | tr -d '\r'; }
# With scale=2 a line and a point are a texel wide, half and a quarter of a pixel, and a texture's level is chosen by texels: a rectangle of
# 2x2 pixels reads the 4x4 level, one of a pixel the 2x2 one
# (half a pixel of blue is 127.5: SwiftShader rounds it up, an RTX 5080 down. Both are right)
half() { sed -e '/^opengl64: lists: /s/ 00007f 000000 404040 000000$/ 000080 000000 404040 000000/' "$1"; }
scaled() { sed -e 's/^\(opengl64: lists: .*\) 0000ff 000000 ffffff 000000$/\1 000080 000000 404040 000000/' -e 's/^opengl64: levels: .*/opengl64: levels: 000000 ff0000 00ff00 ff0000 ff0000 00ff00 ff0000/' "$1"; }

if want node; then
  ok=0
  for row in "scene expected.txt" "more expected-more.txt --more"; do
    set -- $row; o=$d/node-$1.txt; begins='s/^\([^:]*: [^:]*\).*/\1/'
    SW_STRICT=1 SW_CLOCK=16667 timeout 120 node web/run-node.mjs $w $exe ${3:-} > $o 2>&1; rc=$?
    if [ $rc != 0 ]; then result node $1 FAIL "exit $rc: $o"
    elif [ "$(printed $o | sed "$begins")" != "$(sed "$begins" $texts/$2)" ]; then result node $1 FAIL "the lines of $2 are not there: $o"
    elif ! grep -q '^pisco: gpu (null back end): .* 0 of the records were inconsistent$' $o; then result node $1 FAIL "$(grep '^pisco: gpu' $o | head -2 | tr '\n' ' ')"
    else result node $1 PASS "$(sed -n 's/^pisco: gpu (null back end): \(.*\); 0 of the records were inconsistent$/\1/p' $o), all consistent"; ok=$((ok + 1)); fi
  done
  SW_CLOCK=16667 timeout 120 node web/run-node.mjs $w $exe --mistake > $d/node-mistake.txt 2>&1; rc=$?
  told="opengl64: a mistake: compiled 0, a log 1, line 2 1
opengl64: a program that does not link: linked 0, a log 1, used 0502
opengl64: a draw too large: 0505, then 0000
opengl64: errors 0500 0501 0502 0000; no function 1
opengl64: done"
  if [ $rc != 0 ]; then result node --mistake FAIL "exit $rc: $d/node-mistake.txt"
  elif [ "$(printed $d/node-mistake.txt | tail -5)" != "$told" ]; then result node --mistake FAIL "it is told something else: $d/node-mistake.txt"
  else result node --mistake PASS "the logs and the errors"; ok=$((ok + 1)); fi
  passed="node $ok/3"; [ $ok = 3 ] || fail=1
fi

if want chrome; then
  chrome=${CHROME:-}; [ -n "$chrome" ] || { [ "$(uname)" = Darwin ] && chrome="/Applications/Google Chrome.app/Contents/MacOS/Google Chrome" || chrome=google-chrome; }
  if [ ! -x "$chrome" ] && ! command -v "$chrome" > /dev/null; then echo "chrome: skipped (no $chrome)"
  else
    ok=0
    rows=("plain - expected.txt" "scale2 scale=2 expected.txt" "more - expected-more.txt --more" "more-scale2 scale=2 expected-more.txt --more")
    for row in "${rows[@]}"; do
      set -- $row; [ "$2" = - ] && page= || page=$2
      { CHROME="$chrome" PAGE="$page" SW_STRICT=1 SW_CLOCK=16667 TIMEOUT=240 timeout 300 node tools/run-chrome.mjs $w $exe ${4:-} > $d/chrome-$1.txt 2>&1; echo $? > $d/chrome-$1.exit; } &
      [ $1 != scale2 ] || wait   # (two at a time)
    done
    wait
    for row in "${rows[@]}"; do
      set -- $row; name=$1; o=$d/chrome-$name.txt; read=$o; rc=$(cat $d/chrome-$name.exit); expected=$texts/$3; [ "$2" != scale=2 ] || { scaled $expected > $d/$name.expected; expected=$d/$name.expected; half $o > $d/$name.read; read=$d/$name.read; }
      if [ "$rc" != 0 ]; then result chrome $name FAIL "exit $rc: $o"
      elif grep -q -e '^gpu: WebGPU error' -e '^gpu: shader ' -e '^gpu: pipeline ' -e '^page exception' $o; then result chrome $name FAIL "WebGPU refused something: $(grep -e '^gpu: ' -e '^page exception' $o | head -1 | cut -c1-200)"
      elif ! grep -q '^gpu explicit records: .*"skipped":{}}, 1 presents, 0 WebGPU errors$' $o; then result chrome $name FAIL "draws left out, errors, or not 1 present: $o"
      elif ! cmp -s <(printed $read) $expected; then result chrome $name FAIL "prints otherwise than $expected: $o"; diff <(printed $read) $expected | head -6
      elif [ "$2" = scale=2 ] && ! grep -q '^gpu picture: scale 2 ' $o; then result chrome $name FAIL "the back end did not draw larger: $o"
      else result chrome $name PASS "the $(wc -l < $expected | tr -d ' ') lines of $3"; ok=$((ok + 1)); fi
    done
    passed="$passed${passed:+, }chrome $ok/4"; [ $ok = 4 ] || fail=1
  fi
fi
echo "opengl64: passed ${passed:-nothing (no part ran)}"
[ -n "$passed" ] || fail=1
[ $fail = 0 ] && echo PASS || echo FAIL; exit $fail
