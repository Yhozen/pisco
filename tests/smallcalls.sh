#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/run.sh smallcalls: fixtures/smallcalls (nine small Windows functions, a 64-bit and a 32-bit program) built with
# llvm-mingw, lifted and run in Node in strict mode. What it prints must be fixtures/smallcalls/expected.txt
# (expected32.txt: a shorter %p, and DirectInputCreateEx). The lines are the ones Wine 11.22 prints, but for these:
# - SendInput, given a right call: Wine inserts the input. Here none is made, and it fails.
# - SetCaretPos with no caret: Wine says it moved it. Windows documents that only the owner of a caret moves it; it fails.
# - wsprintfW of more than 1023 characters: both write 1023 and a zero; Wine returns 1024. Windows documents the count of
#   the characters stored, and wsprintfA here gives it.
# Then the log: of the cursors made the blank ones are known as blank, and SendInput and SetCaretPos, called twice,
# are said once.
set -uo pipefail
root=$(cd "$(dirname "$0")/.." && pwd); cd "$root"
d=out/smallcalls; mkdir -p $d
fail() { echo "$*"; exit 1; }
fixtures/smallcalls/build.sh $d > $d/build.log 2>&1 || fail "fixtures/smallcalls did not compile ($d/build.log)"
one() { # base, "" or 32
  BASE=$1 tools/build-app.sh $d/smallcalls$2.exe $d/wasm$2 > $d/lift$2.log 2>&1 || fail "fixtures/smallcalls did not build for $1 ($d/lift$2.log)"
  SW_STRICT=1 SW_TRACE=1 timeout 120 node web/run-node.mjs $d/wasm$2/app.wasm $d/smallcalls$2.exe > $d/got$2.log 2>&1 || fail "smallcalls$2.exe did not end well ($d/got$2.log)"
  grep -v '^pisco: ' $d/got$2.log > $d/got$2.txt
  cmp -s $d/got$2.txt fixtures/smallcalls/expected$2.txt || { echo "smallcalls$2 differs from fixtures/smallcalls/expected$2.txt (< ours, > expected):"; diff $d/got$2.txt fixtures/smallcalls/expected$2.txt | head -12; exit 1; }
  local made; made=$(sed -n 's/^pisco: CreateCursor \([0-9x]*\): 0x[0-9a-f]*/\1/p' $d/got$2.log | tr '\n' ';')
  [ "$made" = "32x32;32x32;32x32, blank;10x2, blank;10x2;32x32;0x32, blank;32x32;32x32;" ] || fail "smallcalls$2: the made cursors are: $made"
  for f in SendInput SetCaretPos; do [ "$(grep -c "^pisco: user32: $f: " $d/got$2.log)" = 1 ] || fail "smallcalls$2: $f is not said once ($d/got$2.log)"; done
}
one windows-x64 "" & a=$!; one windows-x86 32 & b=$!
wait $a; ra=$?; wait $b; rb=$?; [ $ra = 0 ] && [ $rb = 0 ] || exit 1
# the pointer of the 64-bit base: drawn for a cursor with a picture; not for the blank one, also once that is destroyed while it is set
[ "$(sed -n 's/^pisco: the pointer is //p' $d/got.log | tr '\n' ';')" = "drawn;not drawn;drawn;not drawn;" ] || fail "smallcalls: the pointer is, in turn: $(grep '^pisco: the pointer is' $d/got.log | tr '\n' ';')"
echo "$(wc -l < fixtures/smallcalls/expected.txt) lines of a 64-bit and $(wc -l < fixtures/smallcalls/expected32.txt) of a 32-bit program as expected; the blank cursors are known, and have no pointer"
