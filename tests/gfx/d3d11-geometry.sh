#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/gfx/d3d11-geometry.sh: geometry shaders that make triangles (docs/spec/shaders.md, "A geometry shader that makes
# triangles"), on fixtures/d3d11-geometry: a program of our own (no game file, no shader compiler) that draws lists and
# strips of triangles and lines, with and without indices, instanced and by the GPU's arguments, through geometry shaders
# with literals, loops, conditions, buffers and instances of their own, into the slices of an array, and reads every slice
# back. Also the primitive's number that a geometry shader gives the pixel shader, and vertices packed at any byte. fixtures/d3d11-geometry/build.sh builds it, tools/build-app.sh lifts it on base/windows-x64.
# node    strict, in Node (the null back end, which draws nothing): the lines without " gpu ", exit 0 (119 where a record
#         is inconsistent), its seven pairs translated at run time, and the one that makes points refused with the reason.
# chrome  in headless Chrome (WebGPU): all the lines of fixtures/d3d11-geometry/expected.txt, no WebGPU error, the three
#         draws left out named once each with the reason; and a second start from the first one's record of pipelines, none failed;
#         and a third one, in a new profile, with that record and the first one's translations as files beside the program.
# D3D11GEOMETRY_PARTS=node,chrome chooses the parts (default both). A run where no part ran is a FAIL.
# Environment: MINGW (see build.sh), JOBS (compiles, default 2), CHROME, GPU.
set -uo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd); cd "$root"
if ! command -v timeout > /dev/null; then timeout() { local s=${1%s}; shift; perl -e 'alarm shift; exec @ARGV or exit 127' "$s" "$@"; }; fi
d=out/d3d11-geometry; fail=0; ran=0; want=fixtures/d3d11-geometry/expected.txt
parts=${D3D11GEOMETRY_PARTS:-node,chrome}
has() { case ",$parts," in *",$1,"*) return 0;; esac; return 1; }
for x in ${parts//,/ }; do case $x in node|chrome) ;; *) echo "D3D11GEOMETRY_PARTS: no part $x (node, chrome)"; echo FAIL; exit 1;; esac; done
result() { printf '%-6s %-10s %s%s\n' "$1" "$2" "$3" "${4:+ ($4)}"; [ "$3" = PASS ] || fail=1; }
mkdir -p $d
fixtures/d3d11-geometry/build.sh $d > $d.fixture.log 2>&1 || { tail -5 $d.fixture.log; echo "the fixture did not build ($d.fixture.log)"; echo FAIL; exit 1; }
app=$d/app/app.wasm
if [ ! -f $app ] || [ ! $app -nt $d/geometry.exe ] || [ -n "$(find rt bases/windows-x64 tools/build-app.sh target/release/lifter -newer $app -print 2>/dev/null | head -1)" ]; then
  env JOBS=${JOBS:-2} BASE=windows-x64 tools/build-app.sh $d/geometry.exe $d/app > $d/build.log 2>&1 || { tail -5 $d/build.log; echo "geometry.exe did not lift or compile ($d/build.log)"; echo FAIL; exit 1; }
fi
no='no translation, and translating it at run time failed: a geometry shader that makes points: only triangle strips are drawn'
lines() { grep '^geometry: ' "$1" | tr -d '\r'; }
# (WebGPU says of a query only whether samples passed, and Chrome on a GPU of Apple's gives no more: with GPU=host the count is not compared)
counted() { if [ "${GPU:-}" = host ]; then sed 's/\(samples that passed: \)[1-9][0-9]*$/\1some/'; else cat; fi; }
if has node; then
  o=$d/node.txt; SW_STRICT=1 SW_CLOCK=16667 timeout 120 node web/run-node.mjs $app $d/geometry.exe > $o 2>&1; rc=$?
  t=$(grep -c '^\(pisco: \)*gpu: shader [0-9a-f]*+[0-9a-f]* translated at run time' $o)
  if [ $rc != 0 ]; then result node geometry FAIL "exit $rc: $o"
  elif ! cmp -s <(lines $o | grep -v ' gpu ') <(grep -v ' gpu ' $want); then result node geometry FAIL "prints otherwise than $want: $o"; diff <(lines $o | grep -v ' gpu ') <(grep -v ' gpu ' $want) | head -4
  elif [ "$t" != 7 ] || [ "$(grep -c "$no" $o)" != 1 ]; then result node geometry FAIL "pairs translated: $t, not 7, refused by name: $(grep -c "$no" $o), not 1: $o"
  else result node geometry PASS "7 pairs translated, one refused by name, all records consistent"; fi
  ran=1
fi
if has chrome; then
  chrome=${CHROME:-}; [ -n "$chrome" ] || { [ "$(uname)" = Darwin ] && chrome="/Applications/Google Chrome.app/Contents/MacOS/Google Chrome" || chrome=google-chrome; }
  if [ ! -x "$chrome" ] && ! command -v "$chrome" > /dev/null; then echo "chrome: skipped (no $chrome)"
  else
    rm -rf "$d/profile" "$d/shaders"
    keep='{ const f = Cache.prototype.put; Cache.prototype.put = function (k, r) { r.clone().text().then((t) => console.log(`kept ${String(k).split("/").pop()} ${t}`)); return f.call(this, k, r); }; }'
    for n in 1 2 3; do
      if [ $n = 3 ]; then
        rm -rf "$d/profile"; mkdir -p $d/shaders; cp $d/pipelines1.txt $d/shaders/pipelines.txt
        node -e 'const fs = require("fs"); for (const l of fs.readFileSync(process.argv[1], "utf8").split("\n")) { const m = /^kept (\S+) (\{.*\})\r?$/.exec(l); if (!m) continue; const t = JSON.parse(m[2]), f = `${process.argv[2]}/${decodeURIComponent(m[1])}`; fs.writeFileSync(`${f}.wgsl`, t.code); fs.writeFileSync(`${f}.json`, JSON.stringify(t.info)); }' $d/chrome1.txt $d/shaders
      fi
      o=$d/chrome$n.txt; CHROME="$chrome" CHROME_PROFILE=$d/profile INIT_SCRIPT="$([ $n = 1 ] && echo "$keep")" PORT=${PORT:-8684} PIPELINES=$d/pipelines$n.txt SW_STRICT=1 SW_CLOCK=16667 TIMEOUT=240 timeout 300 node tools/run-chrome.mjs $app $d/geometry.exe > $o 2>&1; rc=$?
      bad=$(grep -e '^gpu: WebGPU error' -e 'no translation' -e '^gpu: pipeline ' -e '^page exception' $o | grep -v "$no" | head -1 | cut -c1-200)
      if [ $rc != 0 ]; then result chrome "start $n" FAIL "exit $rc: $o"
      elif [ -n "$bad" ]; then result chrome "start $n" FAIL "$bad"
      elif ! cmp -s <(lines $o | counted) <(counted < $want); then result chrome "start $n" FAIL "prints otherwise than $want: $o"; diff <(lines $o | counted) <(counted < $want) | head -6
      elif [ "$(grep -c "$no" $o) $(grep -c 'not drawn from an indexed strip of an indirect draw$' $o) $(grep -c 'not drawn from an indexed strip of more than 1024 indices$' $o)" != '1 1 1' ]; then result chrome "start $n" FAIL "the three draws left out are not named once each: $o"
      elif [ $n = 1 ]; then result chrome "start 1" PASS "$(sed -n 's/^gpu layers: //p' $o); every slice as Direct3D's rules give it"
      else
        # (made: by the warm-up; before: a draw asked for one first, which is as good)
        w=$(grep -o 'warm-up: [0-9]* of [0-9]* recorded made.*; foresight' $o); k=$(grep -c '"vertex"' $d/pipelines1.txt)
        made=$(sed -n 's/^warm-up: \([0-9]*\) of.*/\1/p' <<< "$w"); before=$(sed -n 's/.*, \([0-9]*\) drawn with before.*/\1/p' <<< "$w")
        if [ "$k" = 0 ] || [ "$((made + before))" != "$k" ] || grep -q failed <<< "$w" || ! grep -q '|g=' $d/pipelines1.txt || ! grep -q '|p=2:x' $d/pipelines1.txt; then result chrome "start $n" FAIL "$w, $k in the record: $o"
        elif [ $n = 3 ] && [ "$(ls $d/shaders | grep -c '+.*wgsl$')" != 7 ]; then result chrome "start 3" FAIL "not the seven pairs in $d/shaders"
        else result chrome "start $n" PASS "the first's $k recorded pipelines made, none failed$([ $n = 3 ] && echo ', seven pairs from their files'); the same slices"; fi
      fi
    done
    rm -rf "$d/shaders"
    ran=1
  fi
fi
[ $ran = 1 ] || { echo "no part ran"; fail=1; }
[ $fail = 0 ] && echo PASS || echo FAIL; exit $fail
