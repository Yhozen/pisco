#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/pool-first.sh: a recipe's [quirks] pool_work_first (docs/spec/recipe.md#quirks), on fixtures/pool-first: a
# program of our own that gives work to the thread pool by SubmitThreadpoolWork, TrySubmitThreadpoolCallback and
# QueueUserWorkItem and says, right after each call, whether the callback has returned.
# No game file: fixtures/pool-first/build.sh builds it, tools/build-app.sh lifts it, and it runs strict in Node. Each part
# is said as PASS or FAIL:
# plain    built without a recipe, at 32 and 64 bits, on the host's clock and on a virtual one (SW_CLOCK): no callback has
#          returned when its call returns, as before there was the quirk (fixtures/pool-first/expected.txt)
# first    built with fixtures/pool-first/first/recipe.toml, which says 1000 ms, on the host's clock: a callback of 100 ms
#          has returned; one that waits for something its submitter does afterwards, or holds, has not, and the call took
#          its 1000 ms; a callback that closes its own work, and one that gives work itself; four threads that give 25
#          pieces of work each, all done when their call returned (first/expected.txt)
# first64  the same as a 64-bit program (first64/recipe.toml): the same lines
# virtual  both on a virtual clock, twice each, with the time each call took: 100 and 1000 ms, to the millisecond
#          (first/expected-times.txt)
# Environment: MINGW (see build.sh), JOBS (compiles, default 2).
set -uo pipefail
root=$(cd "$(dirname "$0")/.." && pwd); cd "$root"
if ! command -v timeout > /dev/null; then timeout() { local s=${1%s}; shift; perl -e 'alarm shift; exec @ARGV or exit 127' "$s" "$@"; }; fi
d=out/pool-first; f=fixtures/pool-first; fail=0
result() { printf '%-8s %s%s\n' "$1" "$2" "${3:+ ($3)}"; [ "$2" = PASS ] || fail=1; }
mkdir -p $d
$f/build.sh $d > $d.fixture.log 2>&1 || { tail -5 $d.fixture.log; echo "the fixture did not build ($d.fixture.log)"; echo FAIL; exit 1; }
# app <folder> <exe> [VAR=value ...]: lifted and compiled, unless it is newer than all it is made of
app() {
  local o=$d/$1 exe=$d/$2; shift 2
  if [ -f $o/app.wasm ] && [ $o/app.wasm -nt $exe ] && [ -z "$(find rt bases/windows-x86 bases/windows-x64 tools/build-app.sh target/release/lifter target/release/pisco $f/first/recipe.toml $f/first64/recipe.toml -newer $o/app.wasm -print 2>/dev/null | head -1)" ]; then return; fi
  env JOBS=${JOBS:-2} "$@" tools/build-app.sh $exe $o > $o.log 2>&1 || { tail -5 $o.log; echo "$exe did not lift or compile ($o.log)"; echo FAIL; exit 1; }
}
app plain pool64.exe BASE=windows-x64
app plain32 pool.exe BASE=windows-x86
app first pool.exe RECIPE=$f/first/recipe.toml
app first64 pool64.exe RECIPE=$f/first64/recipe.toml
# run <name> <app folder> <exe> <expected> <clock: host, or microseconds a frame> [arguments]: 0 if it printed <expected>
why=""
run() {
  local o=$d/$1.txt a=$2 exe=$3 want=$4 clock=$5 rc; shift 5; unset SW_CLOCK; [ $clock = host ] || export SW_CLOCK=$clock
  SW_STRICT=1 timeout 120 node web/run-node.mjs $d/$a/app.wasm $d/$exe "$@" > $o 2>&1; rc=$?
  if [ $rc != 0 ]; then why="exit $rc: $o"; return 1; fi
  if ! cmp -s <(tr -d '\r' < $o) $want; then why="$o is not $want (< ours, > expected): $(tr -d '\r' < $o | diff - $want | grep '^[<>]' | head -4 | cut -c1-200)"; return 1; fi
}
n=$(wc -l < $f/expected.txt | tr -d ' ')
if run plain plain pool64.exe $f/expected.txt host && run plain-virtual plain pool64.exe $f/expected.txt 16667 && run plain32 plain32 pool.exe $f/expected.txt host && run plain32-virtual plain32 pool.exe $f/expected.txt 16667; then result plain PASS "$n lines at both widths, on both clocks: no callback has returned when its call returns"; else result plain FAIL "$why"; fi
if run first first pool.exe $f/first/expected.txt host many; then result first PASS "a callback in time has returned, by each of the three calls; one that cannot return takes the call 1000 ms; 100 pieces of work of four threads all done"; else result first FAIL "$why"; fi
if run first64 first64 pool64.exe $f/first/expected.txt host many; then result first64 PASS "a 64-bit program: the same lines"; else result first64 FAIL "$why"; fi
ok=1; for i in 1 2; do
  run virtual$i first pool.exe $f/first/expected-times.txt 16667 times many && run virtual64-$i first64 pool64.exe $f/first/expected-times.txt 16667 times many || { ok=0; break; }
done
[ $ok = 1 ] && result virtual PASS "on a virtual clock, at both widths, twice: 100 and 1000 ms, to the millisecond" || result virtual FAIL "$why"
[ $fail = 0 ] && echo PASS || echo FAIL; exit $fail
