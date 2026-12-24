#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/run.sh pagereads: what a page asks a web server for when an app that runs from a folder reads its files
# (web/browser/worker.js read_file, tools/serve.mjs). fixtures/bigread (a 64-bit Windows program of our own) is built,
# and tests/page-reads.mjs runs it in headless Chrome on files it makes, with a server between that counts: see there.
# First tests/page-ahead.mjs, in Node: web/browser/ahead.js, what is read ahead and what is refused. The rest is
# skipped without llvm-mingw or Chrome. Environment: MINGW (fixtures/bigread/build.sh), CHROME.
set -uo pipefail
root=$(cd "$(dirname "$0")/.." && pwd); cd "$root"
d=out/page-reads; mkdir -p $d/stage
node tests/page-ahead.mjs || { echo FAIL; exit 1; }
fail() { echo "$*"; echo FAIL; exit 1; }
chrome=${CHROME:-}; [ -n "$chrome" ] || { [ "$(uname)" = Darwin ] && chrome="/Applications/Google Chrome.app/Contents/MacOS/Google Chrome" || chrome=google-chrome; }
if [ ! -x "$chrome" ] && ! command -v "$chrome" > /dev/null; then echo "skipped: no $chrome"; exit 0; fi
fixtures/bigread/build.sh $d/stage > $d/build.log 2>&1 || fail "fixtures/bigread did not compile ($d/build.log)"
BASE=windows-x64 tools/build-app.sh $d/stage/bigread.exe $d/wasm > $d/lift.log 2>&1 || fail "fixtures/bigread did not build ($d/lift.log)"
CHROME="$chrome" node tests/page-reads.mjs $d/wasm $d/stage || { echo FAIL; exit 1; }
echo PASS
