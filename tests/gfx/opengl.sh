#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/gfx/opengl.sh: rt/windows-x86/opengl32.c on fixtures/opengl's scene, an OpenGL program of our own: no game
# files. What an id Tech 4 engine asks past OpenGL 1.1: the combine environment, cube maps, texture coordinate
# generation, S3TC, ARB vertex and fragment programs with buffer objects, the stencil test (two sides, each operation,
# the masks, a clear cut by the scissor, glDrawPixels), what a texture is given in parts and levels, and copies of the window into
# one, the state put aside and back, textures read back. Built by fixtures/opengl/build.sh and lifted (tools/build-app.sh), then, each said as PASS or FAIL:
# node    strict in Node (the null GPU back end): exit 0, its lines printed, every record consistent. Then with
#         --mistake, not strict: a program text with a mistake gives GL_INVALID_OPERATION and the mistake's position,
#         what the texture environment does not take gives GL_INVALID_ENUM or GL_INVALID_VALUE, and a GLSL shader with
#         a mistake does not compile and has a log; the program in use goes on when a link of it fails; and a second
#         colour attachment is GL_FRAMEBUFFER_UNSUPPORTED until it is taken off.
#         Then with --states: draws under state that has no effect, and with a program given the text it has, for which
#         no pipeline is made.
#         In the first run's trace: S3TC goes to the GPU as blocks, and copies one after another into a texture are
#         one pass.
# chrome  in headless Chrome (WebGPU on SwiftShader), plain, with scale=2 (docs/rendering.md) and on a device without
#         texture-compression-bc, which gets S3TC decoded (more bytes than the plain run): exit 0, no WebGPU error, no
#         draw left out, and the lines of fixtures/opengl/expected.txt: every pixel the scene reads back is the one
#         OpenGL's rules give (worked out by hand in the fixture's files), at either scale but for one line, blocks or none.
# OPENGL_PARTS=node,chrome chooses the parts (default both). A run where no part ran is a FAIL.
# Environment: MINGW (see build.sh), JOBS (compiles, default 2), CHROME.
set -uo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd); cd "$root"
if ! command -v timeout > /dev/null; then timeout() { local s=${1%s}; shift; perl -e 'alarm shift; exec @ARGV or exit 127' "$s" "$@"; }; fi
d=out/opengl; fail=0; passed=""; exe=$d/openglscene.exe; w=$d/wasm/app.wasm
parts=${OPENGL_PARTS:-node,chrome}
want() { case ",$parts," in *",$1,"*) return 0;; esac; return 1; }
for x in ${parts//,/ }; do case $x in node|chrome) ;; *) echo "OPENGL_PARTS: no part $x (node, chrome)"; echo FAIL; exit 1;; esac; done
result() { printf '%-6s %-12s %s%s\n' "$1" "$2" "$3" "${4:+ ($4)}"; [ "$3" = PASS ] || fail=1; }
mkdir -p $d
fixtures/opengl/build.sh $d > $d.fixture.log 2>&1 || { tail -5 $d.fixture.log; echo "the fixture did not build ($d.fixture.log)"; echo FAIL; exit 1; }
if [ ! -f $w ] || [ ! $w -nt $exe ] || [ -n "$(find rt bases/windows-x86 tools/build-app.sh target/release/lifter -newer $w -print 2>/dev/null | head -1)" ]; then
  env JOBS=${JOBS:-2} tools/build-app.sh $exe $d/wasm > $d.build.log 2>&1 || { tail -5 $d.build.log; echo "the fixture did not lift or compile ($d.build.log)"; echo FAIL; exit 1; }
fi
lines=$(wc -l < fixtures/opengl/expected.txt | tr -d ' ')
# (at scale 2 one line is another: a depth buffer beside a texture of more levels is a second one there, docs/rendering.md)
expected() { if [ "$1" = scale2 ]; then sed 's/^opengl: kept with levels 336699 00ff00/opengl: kept with levels 336699 ff0000/' fixtures/opengl/expected.txt; else cat fixtures/opengl/expected.txt; fi; }
same() { cmp -s <(grep '^opengl: ' "$1" | tr -d '\r') <(expected "$2"); }

if want node; then
  ok=0
  SW_GPU_TRACE=$d/node-trace.txt SW_STRICT=1 SW_CLOCK=16667 timeout 300 node web/run-node.mjs $w $exe > $d/node.txt 2>&1; rc=$?
  if [ $rc != 0 ]; then result node scene FAIL "exit $rc: $d/node.txt"
  elif [ "$(grep -c '^opengl: ' $d/node.txt)" != "$lines" ] || ! grep -q '^opengl: done' $d/node.txt; then result node scene FAIL "its $lines lines are not there: $d/node.txt"
  elif ! grep -q '^pisco: gpu (null back end): .* 0 of the records were inconsistent$' $d/node.txt; then result node scene FAIL "$(grep '^pisco: gpu' $d/node.txt | head -2 | tr '\n' ' ')"
  else result node scene PASS "$(sed -n 's/^pisco: gpu (null back end): \(.*\); 0 of the records were inconsistent$/\1/p' $d/node.txt), all consistent"; ok=$((ok + 1)); fi
  # (DXGI's BC1, BC2 and BC3, one of them state.c's; textures.c's texture of 16x16: its image and the three copies into it)
  blocks=$(grep -c '^resource [0-9]* dim 2 format \(71\|74\|77\) ' $d/node-trace.txt)
  copies=$(awk '$1 == "destroy" && $2 == id {id = 0} /^resource .* format 87 16x16x1 /{id = $2} /^pass /{into = id && $3 == id; p += into} /^draw /{n += into} END {print p + 0, n + 0}' $d/node-trace.txt)
  if [ "$blocks" != 9 ] || [ "$copies" != "1 4" ]; then result node trace FAIL "$blocks textures of blocks, not 9; passes and draws into the texture copied into: $copies, not 1 4: $d/node-trace.txt"
  else result node trace PASS "$blocks textures of blocks; an image and three copies in one pass"; ok=$((ok + 1)); fi
  SW_CLOCK=16667 timeout 300 node web/run-node.mjs $w $exe --mistake > $d/node-mistake.txt 2>&1; rc=$?
  if [ $rc != 0 ]; then result node --mistake FAIL "exit $rc: $d/node-mistake.txt"
  elif ! grep -q '^opengl: a mistake: error 0502 at 11' $d/node-mistake.txt || ! grep -q '^opengl: done' $d/node-mistake.txt; then result node --mistake FAIL "not GL_INVALID_OPERATION at 11: $(grep '^opengl: a mistake' $d/node-mistake.txt)"
  elif ! grep -q '^opengl: environment mistakes: errors 0500 0500 0500 0501' $d/node-mistake.txt; then result node --mistake FAIL "not the texture environment's errors: $(grep '^opengl: environment' $d/node-mistake.txt)"
  elif ! grep -q "^opengl: a shader's mistake: compiled 0, with a log" $d/node-mistake.txt; then result node --mistake FAIL "a GLSL shader with a mistake: $(grep "^opengl: a shader's" $d/node-mistake.txt)"
  elif ! grep -q "^opengl: a link's mistake: 1 then 0, a draw 0000, taken again 0502" $d/node-mistake.txt; then result node --mistake FAIL "a program in use whose link fails: $(grep "^opengl: a link's" $d/node-mistake.txt)"
  elif ! grep -q "^opengl: a second colour: 8cdd 8cdd, off 8cd5" $d/node-mistake.txt; then result node --mistake FAIL "a second colour attachment: $(grep "^opengl: a second" $d/node-mistake.txt)"
  else result node --mistake PASS "GL_INVALID_OPERATION, at 11; the texture environment's errors; a GLSL shader's log; a failed link; a second colour attachment"; ok=$((ok + 1)); fi
  SW_STRICT=1 SW_CLOCK=16667 timeout 300 node web/run-node.mjs $w $exe --states > $d/node-states.txt 2>&1; rc=$?
  pipes() { sed -n 's/^pisco: gpu (null back end): .* \([0-9]*\) pipelines, .*/\1/p' "$1"; }
  if [ $rc != 0 ]; then result node --states FAIL "exit $rc: $d/node-states.txt"
  elif ! grep -q '^opengl: states' $d/node-states.txt || [ -z "$(pipes $d/node.txt)" ] || [ "$(pipes $d/node-states.txt)" != "$(pipes $d/node.txt)" ]; then result node --states FAIL "$(pipes $d/node-states.txt) pipelines, $(pipes $d/node.txt) without the states: $d/node-states.txt"
  else result node --states PASS "the same $(pipes $d/node.txt) pipelines"; ok=$((ok + 1)); fi
  passed="node $ok/4"; [ $ok = 4 ] || fail=1
fi

if want chrome; then
  chrome=${CHROME:-}; [ -n "$chrome" ] || { [ "$(uname)" = Darwin ] && chrome="/Applications/Google Chrome.app/Contents/MacOS/Google Chrome" || chrome=google-chrome; }
  if [ ! -x "$chrome" ] && ! command -v "$chrome" > /dev/null; then echo "chrome: skipped (no $chrome)"
  else
    ok=0; kib() { sed -n 's/^gpu sent: 1 frames; the first \([0-9]*\)[.0-9]* KiB.*/\1/p' $1; }
    for row in "plain " "scale2 scale=2" "decoded without=texture-compression-bc"; do
      set -- $row; name=$1; page=${2:-}; o=$d/chrome-$name.txt
      CHROME="$chrome" PAGE="$page" SW_STRICT=1 SW_CLOCK=16667 TIMEOUT=240 timeout 300 node tools/run-chrome.mjs $w $exe > $o 2>&1; rc=$?
      if [ $rc != 0 ]; then result chrome "${page:-plain}" FAIL "exit $rc: $o"
      elif grep -q -e '^gpu: WebGPU error' -e '^gpu: shader ' -e '^gpu: pipeline ' -e '^page exception' $o; then result chrome "${page:-plain}" FAIL "WebGPU refused something: $(grep -e '^gpu: ' -e '^page exception' $o | head -1 | cut -c1-200)"
      elif ! grep -q '^gpu explicit records: .*"skipped":{}}, 1 presents, 0 WebGPU errors$' $o; then result chrome "${page:-plain}" FAIL "draws left out, errors, or not 1 present: $o"
      elif ! same $o $name; then result chrome "${page:-plain}" FAIL "prints otherwise than fixtures/opengl/expected.txt: $o"; diff <(grep '^opengl: ' $o | tr -d '\r') <(expected $name) | head -6
      elif [ $name = decoded ] && [ "$(kib $o)" -le "$(kib $d/chrome-plain.txt)" ]; then result chrome "$name" FAIL "sent $(kib $o) KiB, with blocks $(kib $d/chrome-plain.txt): the same textures"
      elif [ $name = scale2 ] && ! grep -q '^gpu picture: scale 2 ' $o; then result chrome "$page" FAIL "the back end did not draw larger: $o"
      else result chrome "${page:-plain}" PASS "the $lines lines of expected.txt"; ok=$((ok + 1)); fi
    done
    passed="$passed${passed:+, }chrome $ok/3"; [ $ok = 3 ] || fail=1
  fi
fi
echo "opengl: passed ${passed:-nothing (no part ran)}"
[ -n "$passed" ] || fail=1
[ $fail = 0 ] && echo PASS || echo FAIL; exit $fail
