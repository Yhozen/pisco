#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/run.sh filewaits: what an app's threads do with files while one thread's read waits for the disk or the server
# (rt/vfs.c read_from), on fixtures/file-waits, a 64-bit Windows program of our own, whose slow files are answered 600 ms
# late: tests/file-waits.mjs has what is checked. Other files are read, opened, written and closed, and events waited
# for, meanwhile; four reads by one handle go on together; two threads that read at a file's position get each part once;
# a file closed, renamed, deleted or written while it is read is read well; and 800 reads by one handle on four threads,
# with a fifth that makes, renames and deletes files. In Node, and in headless Chrome (skipped without it).
# Environment: MINGW, CHROME.
set -uo pipefail
root=$(cd "$(dirname "$0")/.." && pwd); cd "$root"
MINGW=${MINGW:-$HOME/tools/llvm-mingw-20261117-ucrt-ubuntu-22.04-x86_64}; export MINGW
if [ "${1:-}" = can ]; then [ -x "$MINGW/bin/x86_64-w64-mingw32-clang" ] || { echo "no llvm-mingw at MINGW=$MINGW (tools/setup-toolchain.sh mingw)"; exit 1; }; exit 0; fi
d=out/file-waits; mkdir -p $d/stage
fail() { echo "file-waits: $*"; exit 1; }
fixtures/file-waits/build.sh $d/stage > $d/build.log 2>&1 || fail "the fixture does not compile ($d/build.log)"
BASE=windows-x64 tools/build-app.sh $d/stage/file-waits.exe $d/wasm > $d/lift.log 2>&1 || fail "does not build ($d/lift.log)"
node tests/file-waits.mjs $d/wasm $d/stage node || exit 1
chrome=${CHROME:-}; [ -n "$chrome" ] || { [ "$(uname)" = Darwin ] && chrome="/Applications/Google Chrome.app/Contents/MacOS/Google Chrome" || chrome=$(command -v google-chrome || true); }
if [ -z "$chrome" ] || [ ! -x "$chrome" ]; then echo "the page not run: no Chrome"; else CHROME="$chrome" node tests/file-waits.mjs $d/wasm $d/stage chrome || exit 1; fi
rm -f $d/stage/*.bin
