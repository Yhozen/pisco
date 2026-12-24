#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/gfx/picture.sh: the host's picture options (docs/rendering.md: the render scale, the anisotropy, the frame
# drawn into the display's pixels) on fixtures/d3d9's scene, a Direct3D 9 program of our own: no game files.
# Built by fixtures/d3d9/build.sh and lifted (tools/build-app.sh), then, each said as PASS or FAIL:
# node    strict in Node (the null GPU back end): exit 0, its seven lines printed, an off-screen plain surface's copy
#         the same as the surface, every record consistent; then the
#         same with SW_GPU_DRAWS=before (the ring read as before, docs/rendering.md#the-switch): the same lines.
# chrome  in headless Chrome (WebGPU on SwiftShader) with fixtures/d3d9/sessions/d3d9scene.json, once for each row.
#         Every run must end with exit 0 and no WebGPU error, leave no draw out, and print the lines of
#         fixtures/d3d9/expected.txt: what the app wrote into a target and what it drew on whole pixels reads back
#         the same whatever the options are (the checksums there are those of the pictures scene.c describes,
#         computed apart).
#   plain            no option: no pixel between two colours (the target's, the triangle's edge); a 320x240 shot; the
#                    back end says nothing about the picture (with no option the canvas keeps the frame's size)
#   scale=2          pixels between two colours in the target read back and on the triangle's edge; a 640x480 shot
#                    whose sky (the triangle and the target shown), averaged 2x2, is the plain one but for the edges:
#                    a mean difference under 1 of 255 in every channel; the back end says 6 targets drawn larger, 1
#                    write and 4 read-backs in the app's pixels, 1 depth texture added, the frame drawn by area
#   scale=4          as scale=2: a 1280x960 shot, and more pixels between two colours than at 2
#   aniso=16         no pixel between two colours; at least one and a half times plain's white ground pixels (level 0
#                    of the ground's texture reaches further); the sky of its shot is the plain one's, exactly
#   scale=2&aniso=16 both: scale=2's counts of pixels between two colours, and more white ground than either alone
#   present=display  plain's numbers and plain's shot, exactly (the frame is what the app drew: only the canvas
#                    differs); the back end says the frame went into another size by area
#   SW_GPU_DRAWS=before, and with scale=2: the draws and the ring's reader as before (docs/rendering.md#the-switch):
#                    plain's and scale=2's numbers and shots, exactly, and the page says it took the old path
# PICTURE_PARTS=node,chrome chooses the parts (default both). A run where no part ran is a FAIL.
# Environment: MINGW (see build.sh), JOBS (compiles, default 2), CHROME.
set -uo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd); cd "$root"
if ! command -v timeout > /dev/null; then timeout() { local s=${1%s}; shift; perl -e 'alarm shift; exec @ARGV or exit 127' "$s" "$@"; }; fi
d=out/d3d9; fail=0; passed=""; exe=$d/d3d9scene.exe; w=$d/wasm/app.wasm
parts=${PICTURE_PARTS:-node,chrome}
want() { case ",$parts," in *",$1,"*) return 0;; esac; return 1; }
for x in ${parts//,/ }; do case $x in node|chrome) ;; *) echo "PICTURE_PARTS: no part $x (node, chrome)"; echo FAIL; exit 1;; esac; done
result() { printf '%-6s %-24s %s%s\n' "$1" "$2" "$3" "${4:+ ($4)}"; [ "$3" = PASS ] || fail=1; }
mkdir -p $d
fixtures/d3d9/build.sh $d > $d.fixture.log 2>&1 || { tail -5 $d.fixture.log; echo "the fixture did not build ($d.fixture.log)"; echo FAIL; exit 1; }
if [ ! -f $w ] || [ ! $w -nt $exe ] || [ -n "$(find rt bases/windows-x86 tools/build-app.sh target/release/lifter -newer $w -print 2>/dev/null | head -1)" ]; then
  env JOBS=${JOBS:-2} tools/build-app.sh $exe $d/wasm > $d.build.log 2>&1 || { tail -5 $d.build.log; echo "the fixture did not lift or compile ($d.build.log)"; echo FAIL; exit 1; }
fi
# the lines every run prints, as expected.txt has them (the count of pixels between two colours aside)
same() { cmp -s <(grep '^d3d9scene: ' "$1" | tr -d '\r' | grep -v '^d3d9scene: frame ' | sed 's/, [0-9]* pixels neither$//') fixtures/d3d9/expected.txt; }
neither() { sed -n 's/^d3d9scene: target .*, \([0-9]*\) pixels neither.*/\1/p' "$1"; }
white() { sed -n 's/^d3d9scene: frame .* ground white on \([0-9]*\) pixels.*/\1/p' "$1"; }
edge() { sed -n "s/^d3d9scene: frame .* the triangle's edge on \([0-9]*\) pixels.*/\1/p" "$1"; }

if want node; then
  SW_STRICT=1 SW_CLOCK=16667 timeout 300 node web/run-node.mjs $w $exe > $d/node.txt 2>&1; rc=$?
  if [ $rc != 0 ]; then result node d3d9scene FAIL "exit $rc: $d/node.txt"
  elif [ "$(grep -c '^d3d9scene: ' $d/node.txt)" != 7 ] || ! grep -q '^d3d9scene: 60 frames' $d/node.txt; then result node d3d9scene FAIL "its seven lines are not there: $d/node.txt"
  elif ! grep -q '^d3d9scene: plain 16x16 checksum \([0-9a-f]*\), its copy by StretchRect made (\1), a stretched one refused' $d/node.txt; then result node d3d9scene FAIL "an off-screen plain surface's copy: $(grep '^d3d9scene: plain' $d/node.txt | tr -d '\r')"
  elif ! grep -q '^pisco: gpu (null back end): .* 0 of the records were inconsistent$' $d/node.txt; then result node d3d9scene FAIL "$(grep '^pisco: gpu' $d/node.txt | head -2 | tr '\n' ' ')"
  else result node d3d9scene PASS "$(sed -n 's/^pisco: gpu (null back end): \(.*\); 0 of the records were inconsistent$/\1/p' $d/node.txt), all consistent"; passed="node"; fi
  if [ -n "$passed" ]; then
    SW_GPU_DRAWS=before SW_STRICT=1 SW_CLOCK=16667 timeout 300 node web/run-node.mjs $w $exe > $d/node-before.txt 2>&1; rc=$?
    if [ $rc != 0 ]; then result node "SW_GPU_DRAWS=before" FAIL "exit $rc: $d/node-before.txt"
    elif ! cmp -s <(grep -e '^d3d9scene: ' -e '^pisco: gpu' $d/node.txt) <(grep -e '^d3d9scene: ' -e '^pisco: gpu' $d/node-before.txt); then result node "SW_GPU_DRAWS=before" FAIL "its lines are not the new reader's: $d/node-before.txt"
    else result node "SW_GPU_DRAWS=before" PASS "the same lines"; passed="node 2/2"; fi
    [ "$passed" = "node 2/2" ] || passed="node 1/2"
  fi
fi

if want chrome; then
  chrome=${CHROME:-}; [ -n "$chrome" ] || { [ "$(uname)" = Darwin ] && chrome="/Applications/Google Chrome.app/Contents/MacOS/Google Chrome" || chrome=google-chrome; }
  if [ ! -x "$chrome" ] && ! command -v "$chrome" > /dev/null; then echo "chrome: skipped (no $chrome)"
  else
    ok=0; mkdir -p $d/shots
    # play <name> <page options>: 0 when the run itself is right (the row's own checks come after)
    play() {
      local name=$1 out=$d/chrome-$1.txt rc
      rm -f $d/wasm/shots/d3d9scene.png $d/shots/$name.png
      CHROME="$chrome" PAGE="$2" SW_STRICT=1 SW_SESSION=fixtures/d3d9/sessions/d3d9scene.json SW_CLOCK=16667 TIMEOUT=240 timeout 300 node tools/run-chrome.mjs $w $exe > $out 2>&1; rc=$?
      [ $rc = 0 ] || { result chrome "${2:-plain}" FAIL "exit $rc: $out"; return 1; }
      if grep -q -e '^gpu: WebGPU error' -e '^gpu: shader ' -e '^gpu: pipeline ' -e '^page exception' $out; then result chrome "${2:-plain}" FAIL "WebGPU refused something: $(grep -e '^gpu: ' -e '^page exception' $out | head -1 | cut -c1-200)"; return 1; fi
      grep -q '^gpu explicit records: .*"skipped":{}}, 60 presents, 0 WebGPU errors$' $out || { result chrome "${2:-plain}" FAIL "draws left out, errors, or not 60 presents: $out"; return 1; }
      same $out || { result chrome "${2:-plain}" FAIL "prints otherwise than fixtures/d3d9/expected.txt: $out"; diff <(grep '^d3d9scene: ' $out | grep -v '^d3d9scene: frame ' | sed 's/, [0-9]* pixels neither$//') fixtures/d3d9/expected.txt | head -4; return 1; }
      [ -f $d/wasm/shots/d3d9scene.png ] || { result chrome "${2:-plain}" FAIL "no shot: $out"; return 1; }
      cp $d/wasm/shots/d3d9scene.png $d/shots/$name.png
    }
    size() { python3 -I -c 'import struct, sys; print("%dx%d" % struct.unpack(">II", open(sys.argv[1], "rb").read()[16:24]))' "$1"; }
    # sky <shot> <scale>: the sky part of a shot against plain's: "<largest of the three means> <largest difference>"
    sky() { python3 -I tools/oracle-wine/shot-compare.py $d/shots/$1.png $d/shots/plain.png --scale $2 --box 0,0,320,118 | tail -1 | awk '{ m = $1; if ($2 > m) m = $2; if ($3 > m) m = $3; print m, $6 }'; }
    said() { grep '^gpu picture: ' $d/chrome-$1.txt | head -1; }

    if play plain ""; then
      if [ "$(neither $d/chrome-plain.txt)" != 0 ] || [ "$(edge $d/chrome-plain.txt)" != 0 ]; then result chrome plain FAIL "pixels between two colours without a render scale: $d/chrome-plain.txt"
      elif [ "$(size $d/shots/plain.png)" != 320x240 ]; then result chrome plain FAIL "the shot is $(size $d/shots/plain.png)"
      elif [ -n "$(said plain)" ]; then result chrome plain FAIL "the back end changed the picture without being asked: $(said plain)"
      else result chrome plain PASS "$(white $d/chrome-plain.txt) white ground pixels, no pixel between two colours"; ok=$((ok + 1)); fi
    fi
    base_white=$(white $d/chrome-plain.txt 2>/dev/null); last=0
    for k in 2 4; do
      if [ -f $d/shots/plain.png ] && play scale$k "scale=$k"; then
        o=$d/chrome-scale$k.txt; n=$(neither $o); e=$(edge $o); s=($(sky scale$k $k))
        if [ "${n:-0}" -le $last ] || [ "${e:-0}" -le 0 ]; then result chrome "scale=$k" FAIL "pixels between two colours: $n in the target, $e on the edge"
        elif [ "$(size $d/shots/scale$k.png)" != $((320 * k))x$((240 * k)) ]; then result chrome "scale=$k" FAIL "the shot is $(size $d/shots/scale$k.png)"
        elif ! awk -v m="${s[0]:-9}" 'BEGIN { exit !(m < 1) }'; then result chrome "scale=$k" FAIL "its sky, averaged, is not plain's: mean difference ${s[0]:-?}"
        elif ! said scale$k | grep -q "^gpu picture: scale $k (6 targets drawn larger, 1 writes and 4 read-backs in the app's pixels, 1 depth textures added), .* by area"; then result chrome "scale=$k" FAIL "the back end says: $(said scale$k)"
        else result chrome "scale=$k" PASS "$n pixels between two colours in the target, $e on the edge; the sky averaged is plain's within ${s[0]}"; ok=$((ok + 1)); last=$n; fi
      fi
    done
    if [ -f $d/shots/plain.png ] && play aniso16 "aniso=16"; then
      o=$d/chrome-aniso16.txt; a=$(white $o); s=($(sky aniso16 1))
      if [ "$(neither $o)" != 0 ] || [ "$(edge $o)" != 0 ]; then result chrome "aniso=16" FAIL "pixels between two colours: $o"
      elif [ "${a:-0}" -lt $(( ${base_white:-0} * 3 / 2 )) ]; then result chrome "aniso=16" FAIL "$a white ground pixels, plain has $base_white"
      elif [ "${s[1]:-9}" != 0 ]; then result chrome "aniso=16" FAIL "its sky is not plain's: largest difference ${s[1]:-?}"
      else result chrome "aniso=16" PASS "$a white ground pixels, plain has $base_white"; ok=$((ok + 1)); fi
    fi
    if [ -f $d/chrome-scale2.txt ] && [ -f $d/chrome-aniso16.txt ] && play scale2-aniso16 "scale=2&aniso=16"; then
      o=$d/chrome-scale2-aniso16.txt; b=$(white $o)
      if [ "$(neither $o)" != "$(neither $d/chrome-scale2.txt)" ] || [ "$(edge $o)" != "$(edge $d/chrome-scale2.txt)" ]; then result chrome "scale=2&aniso=16" FAIL "its edges are not scale=2's: $o"
      elif [ "${b:-0}" -le "$(white $d/chrome-aniso16.txt)" ] || [ "${b:-0}" -le "$(white $d/chrome-scale2.txt)" ]; then result chrome "scale=2&aniso=16" FAIL "$b white ground pixels: not more than either alone"
      else result chrome "scale=2&aniso=16" PASS "$b white ground pixels"; ok=$((ok + 1)); fi
    fi
    if [ -f $d/shots/plain.png ] && play display "present=display"; then
      o=$d/chrome-display.txt
      if [ "$(white $o)" != "$base_white" ] || [ "$(neither $o)" != 0 ] || [ "$(edge $o)" != 0 ]; then result chrome "present=display" FAIL "its numbers are not plain's: $o"
      elif ! cmp -s $d/shots/display.png $d/shots/plain.png; then result chrome "present=display" FAIL "its shot is not plain's"
      elif ! said display | grep -q '^gpu picture: scale 1 .* the frame 320x240 into [0-9]*x[0-9]* by area'; then result chrome "present=display" FAIL "the back end says: $(said display)"
      else result chrome "present=display" PASS "$(said display | sed 's/.*, the frame/the frame/')"; ok=$((ok + 1)); fi
    fi
    # the old path (docs/rendering.md#the-switch): what it draws is what the new one draws, pixel for pixel
    for row in "plain " "scale2 scale=2&"; do
      set -- $row; was=$1; opts=${2:-}; name=before-$was; label="${opts}SW_GPU_DRAWS=before"
      if [ -f $d/shots/$was.png ] && play $name "${opts}SW_GPU_DRAWS=before"; then
        o=$d/chrome-$name.txt; p=$d/chrome-$was.txt
        if [ "$(white $o)" != "$(white $p)" ] || [ "$(neither $o)" != "$(neither $p)" ] || [ "$(edge $o)" != "$(edge $p)" ]; then result chrome "$label" FAIL "its numbers are not $was's: $o"
        elif ! cmp -s $d/shots/$name.png $d/shots/$was.png; then result chrome "$label" FAIL "its shot is not $was's"
        elif ! grep -q "^gpu: the draws and the ring's reader as before" $o; then result chrome "$label" FAIL "the page did not take the old path: $o"
        else result chrome "$label" PASS "$was's numbers and shot"; ok=$((ok + 1)); fi
      fi
    done
    passed="$passed${passed:+, }chrome $ok/8"; [ $ok = 8 ] || fail=1
  fi
fi
echo "picture: passed ${passed:-nothing (no part ran)}"
[ -n "$passed" ] || fail=1
[ $fail = 0 ] && echo PASS || echo FAIL; exit $fail
