#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/run.sh codepages: fixtures/codepages (MultiByteToWideChar and WideCharToMultiByte) as a 64-bit and a 32-bit program in
# Node, strict. The 64-bit one must print fixtures/codepages/expected.txt, the 32-bit one all of it but the
# last two lines (1252's own letters: a 32-bit program's 1252 is Latin-1 here), which is what Windows itself prints
# (.github/workflows/answers-windows.yml runs the two programs there).
set -uo pipefail
root=$(cd "$(dirname "$0")/.." && pwd); cd "$root"
d=out/codepages; mkdir -p $d
fail() { echo "$*"; exit 1; }
fixtures/codepages/build.sh $d > $d/build.log 2>&1 || fail "fixtures/codepages did not compile ($d/build.log)"
one() { # base, "" or 32
  BASE=$1 tools/build-app.sh $d/codepages$2.exe $d/wasm$2 > $d/lift$2.log 2>&1 || fail "fixtures/codepages did not build for $1 ($d/lift$2.log)"
  SW_STRICT=1 timeout 120 node web/run-node.mjs $d/wasm$2/app.wasm $d/codepages$2.exe > $d/got$2.txt 2>&1 || fail "codepages$2.exe did not end well ($d/got$2.txt)"
  if [ -n "$2" ]; then head -n -2 fixtures/codepages/expected.txt; else cat fixtures/codepages/expected.txt; fi > $d/want$2.txt
  cmp -s $d/got$2.txt $d/want$2.txt || { echo "codepages$2 differs from fixtures/codepages/expected.txt (< ours, > expected):"; diff $d/got$2.txt $d/want$2.txt | head -12; exit 1; }
}
one windows-x64 "" & a=$!; one windows-x86 32 & b=$!
wait $a; ra=$?; wait $b; rb=$?; [ $ra = 0 ] && [ $rb = 0 ] || exit 1
echo "$(wc -l < fixtures/codepages/expected.txt) lines of UTF-8, broken UTF-8 and named code pages, as Windows prints them, in a 64-bit and a 32-bit program"
