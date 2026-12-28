#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/gfx/uploads.sh: web/gpu/uploads.js, buffers' bytes through mapped buffers, in headless Chrome (uploads.html): 300 segments
# of writes over each other, each write to a pair of buffers, one through it and one by queue.writeBuffer. After each segment
# the two must be the same, with no WebGPU error, and each way it can go must have been taken: uploads.txt. Skipped without
# Chrome. (tests/uploads.mjs has the same order on a stand-in, with more cases)
# Environment: CHROME, GPU (tools/run-chrome.mjs).
set -uo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd); cd "$root"
chrome=${CHROME:-}; [ -n "$chrome" ] || { [ "$(uname)" = Darwin ] && chrome="/Applications/Google Chrome.app/Contents/MacOS/Google Chrome" || chrome=google-chrome; }
if [ ! -x "$chrome" ] && ! command -v "$chrome" > /dev/null; then echo "skipped (no $chrome)"; exit 0; fi
d=out/uploads; mkdir -p $d; rm -f $d/port
port=$(node -e 'const s = require("net").createServer().listen(0, "127.0.0.1", () => { console.log(s.address().port); s.close(); })')
node tools/serve.mjs "$port" . --parent $$ > $d/server.txt 2>&1 & server=$!; trap 'kill $server 2>/dev/null' EXIT
for _ in $(seq 50); do curl -s -o /dev/null "http://127.0.0.1:$port/tests/gfx/uploads.html" && break; sleep 0.2; done
CHROME="$chrome" TIMEOUT=120 URL="http://127.0.0.1:$port/tests/gfx/uploads.html" node tools/run-chrome.mjs > $d/chrome.txt 2>&1; rc=$?
if [ $rc = 0 ] && diff $d/chrome.txt tests/gfx/uploads.txt; then echo "PASS uploads: 1,200 buffers as writeBuffer gives them"
else echo "exit $rc: $d/chrome.txt"; echo "FAIL uploads"; exit 1; fi
