#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/gfx/floatscan.sh: the back end's debug aid ?floatscan= (web/gpu/floatscan.js), in headless Chrome, on textures
# whose texels the test's page wrote (floatscan.html): a NaN, two infinities, a value below 0 and one over the limit in
# each of the seven float formats, a level of a layer, a texture that does not change, a small one and a larger one in
# one list, and the log of all commands. Its lines must be floatscan.txt's. Skipped without Chrome.
# Environment: CHROME, GPU (tools/run-chrome.mjs).
set -uo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd); cd "$root"
chrome=${CHROME:-}; [ -n "$chrome" ] || { [ "$(uname)" = Darwin ] && chrome="/Applications/Google Chrome.app/Contents/MacOS/Google Chrome" || chrome=google-chrome; }
if [ ! -x "$chrome" ] && ! command -v "$chrome" > /dev/null; then echo "skipped (no $chrome)"; exit 0; fi
d=out/floatscan; mkdir -p $d; rm -f $d/port
port=$(node -e 'const s = require("net").createServer().listen(0, "127.0.0.1", () => { console.log(s.address().port); s.close(); })')
node tools/serve.mjs "$port" . --parent $$ > $d/server.txt 2>&1 & server=$!; trap 'kill $server 2>/dev/null' EXIT
for _ in $(seq 50); do curl -s -o /dev/null "http://127.0.0.1:$port/tests/gfx/floatscan.html" && break; sleep 0.2; done
CHROME="$chrome" TIMEOUT=120 URL="http://127.0.0.1:$port/tests/gfx/floatscan.html" node tools/run-chrome.mjs > $d/chrome.txt 2>&1; rc=$?
if [ $rc = 0 ] && diff $d/chrome.txt tests/gfx/floatscan.txt; then echo "PASS floatscan: $(grep -c '^floatscan f' $d/chrome.txt) counts and $(grep -c '^trace' $d/chrome.txt) commands as expected"
else echo "exit $rc: $d/chrome.txt"; echo "FAIL floatscan"; exit 1; fi
