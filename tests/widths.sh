#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/widths.sh <name> <what it checks>: fixtures/<name>/<name>.c, a program of our own that prints what Windows'
# functions answer, built with llvm-mingw for 32 and for 64 bits, lifted, and run strict in Node. Both must print
# fixtures/<name>/expected.txt, and the runtime's own log must be the fixture's log.txt (none: empty). A fixture's args.txt
# is the program's arguments, one a line.
# Environment: MINGW (llvm-mingw's folder), JOBS (compiles, default 2).
set -uo pipefail
root=$(cd "$(dirname "$0")/.." && pwd); cd "$root"
if ! command -v timeout > /dev/null; then timeout() { local s=${1%s}; shift; perl -e 'alarm shift; exec @ARGV or exit 127' "$s" "$@"; }; fi
n=$1; f=fixtures/$n; d=out/$n; fail=0; mkdir -p $d
MINGW=${MINGW:-$HOME/tools/llvm-mingw-20261117-ucrt-ubuntu-22.04-x86_64}
args=(); if [ -f $f/args.txt ]; then while IFS= read -r a; do args+=("$a"); done < $f/args.txt; fi
for w in 32 64; do
  [ $w = 32 ] && { cpu=i686; base=windows-x86; } || { cpu=x86_64; base=windows-x64; }
  exe=$d/$n$w.exe; o=$d/$w.txt
  $MINGW/bin/$cpu-w64-mingw32-clang -O2 -Wall -Wextra $f/$n.c -o $exe -lws2_32 > $d/build$w.log 2>&1 || { tail -5 $d/build$w.log; echo "FAIL: $f did not compile for $w bits ($d/build$w.log)"; exit 1; }
  JOBS=${JOBS:-2} BASE=$base tools/build-app.sh $exe $d/app$w > $d/lift$w.log 2>&1 || { tail -5 $d/lift$w.log; echo "FAIL: $exe did not build ($d/lift$w.log)"; exit 1; }
  SW_STRICT=1 timeout 120 node web/run-node.mjs $d/app$w/app.wasm $exe ${args[@]+"${args[@]}"} > $o 2> $d/$w.log; rc=$?
  if [ $rc != 0 ] || ! cmp -s <(tr -d '\r' < $o) $f/expected.txt; then
    echo "FAIL: $w bits, exit $rc: $o is not expected.txt (< ours, > expected):"; tr -d '\r' < $o | diff - $f/expected.txt | head -${DIFF_LINES:-12} | cut -c1-300; fail=1
  fi
  if [ -f $f/log.txt ]; then want=$f/log.txt; else want=/dev/null; fi
  cmp -s $d/$w.log $want || { echo "FAIL: $w bits: the log ($d/$w.log, <) is not $want (>):"; diff $d/$w.log $want | head -6 | cut -c1-300; fail=1; }
done
[ $fail = 0 ] && echo "$(wc -l < $f/expected.txt | tr -d ' ') lines as expected, at 32 and 64 bits: $2"
exit $fail
