#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/run.sh stops: what a long frame of the page waited for (&hitches=, web/gpu/stops.js), and three waits that are
# not there any more: a shader's files asked of the server when its bytes are at hand, compute pipelines one after another,
# and a record of pipelines that stays in the page. First tests/stops.mjs, in Node: the log's sums. Then
# fixtures/d3d11-pipes (a 64-bit Direct3D 11 program of our own) is built, and tests/page-stops.mjs runs it in headless
# Chrome through a server that answers late: see there. That half is skipped without llvm-mingw or Chrome.
# PARTS=<part>,... : only those of its parts. Environment: MINGW (the fixture's build.sh), JOBS, CHROME, GPU.
set -uo pipefail
root=$(cd "$(dirname "$0")/.." && pwd); cd "$root"
d=out/page-stops; mkdir -p $d/stage
node tests/stops.mjs || { echo FAIL; exit 1; }
fail() { echo "$*"; echo FAIL; exit 1; }
chrome=${CHROME:-}; [ -n "$chrome" ] || { [ "$(uname)" = Darwin ] && chrome="/Applications/Google Chrome.app/Contents/MacOS/Google Chrome" || chrome=google-chrome; }
if [ ! -x "$chrome" ] && ! command -v "$chrome" > /dev/null; then echo "skipped: no $chrome"; exit 0; fi
fixtures/d3d11-pipes/build.sh $d/stage > $d/build.log 2>&1 || fail "fixtures/d3d11-pipes did not compile ($d/build.log)"
JOBS=${JOBS:-2} BASE=windows-x64 tools/build-app.sh $d/stage/pipes64.exe $d/wasm > $d/lift.log 2>&1 || fail "fixtures/d3d11-pipes did not build ($d/lift.log)"
parts=${PARTS:-}
CHROME="$chrome" node tests/page-stops.mjs $d/wasm $d/stage ${parts//,/ }
