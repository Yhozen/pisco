#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/run.sh polls: loops that wait for another thread by reading memory and nothing else (rt/cpu.h REREAD,
# docs/how-it-works.md), on fixtures/polls: a program of our own, built with llvm-mingw for 32 and for 64 bits,
# lifted, and run strict in Node on the host's clock and on a virtual one. Each of the four runs must print
# fixtures/polls/expected.txt within 15 s. Without REREAD the compiler reads the loop's memory once and the first run
# waits until the time limit. Environment: MINGW (see fixtures/polls/build.sh), JOBS (compiles, default 2).
set -uo pipefail
root=$(cd "$(dirname "$0")/.." && pwd); cd "$root"
if ! command -v timeout > /dev/null; then timeout() { local s=${1%s}; shift; perl -e 'alarm shift; exec @ARGV or exit 127' "$s" "$@"; }; fi
d=out/polls; f=fixtures/polls; fail=0; mkdir -p $d
$f/build.sh $d > $d/build.log 2>&1 || { tail -5 $d/build.log; echo "FAIL: fixtures/polls did not compile ($d/build.log)"; exit 1; }
for w in 32 64; do
  exe=$d/polls${w#32}.exe; [ $w = 32 ] && base=windows-x86 || base=windows-x64
  JOBS=${JOBS:-2} BASE=$base tools/build-app.sh $exe $d/app$w > $d/lift$w.log 2>&1 || { tail -5 $d/lift$w.log; echo "FAIL: $exe did not build ($d/lift$w.log)"; exit 1; }
  n=$(grep -c 'REREAD();' $d/app$w/app*.c | awk -F: '{s += $NF} END {print s}')
  [ "$n" -ge 3 ] || { echo "FAIL: $w bits: $n loops read again in the lifted C, not the fixture's 3 ($d/app$w)"; fail=1; }
  for clock in host 16667; do
    o=$d/$w-$clock.txt; unset SW_CLOCK; [ $clock = host ] || export SW_CLOCK=$clock
    SW_STRICT=1 timeout 15 node web/run-node.mjs $d/app$w/app.wasm $exe > $o 2>&1; rc=$?
    if [ $rc = 0 ] && cmp -s <(tr -d '\r' < $o) $f/expected.txt; then continue; fi
    echo "FAIL: $w bits, SW_CLOCK=$clock, exit $rc$([ $rc = 124 ] && echo ' (the time limit, 15 s)'): $o is not expected.txt (< ours, > expected):"
    tr -d '\r' < $o | diff - $f/expected.txt | head -8 | cut -c1-300; fail=1
  done
done
[ $fail = 0 ] && echo "$(wc -l < $f/expected.txt | tr -d ' ') lines as expected, at 32 and 64 bits, on the host's clock and a virtual one: loops that only read, with and without pause, 2000 rounds each"
exit $fail
