#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/one-processor.sh: a recipe's [quirks] one_processor (docs/spec/recipe.md#quirks), on fixtures/one-processor: a
# 32-bit program of our own whose lock is a plain read and a plain write, as the one in Thief Gold's heap. No game file:
# fixtures/one-processor/build.sh builds it, tools/build-app.sh lifts it with its recipe, and it runs strict in Node.
# turns    ten runs, five on the host's clock and five on a virtual one (SW_CLOCK): four threads that take the lock
#          20,000 times each are never in it together, events and callbacks go on, a thread that computes leaves the
#          others their turn, what runs after C's longjmp has it too (fixtures/one-processor/expected.txt)
# Environment: MINGW (see build.sh), JOBS (compiles, default 2).
set -uo pipefail
root=$(cd "$(dirname "$0")/.." && pwd); cd "$root"
if ! command -v timeout > /dev/null; then timeout() { local s=${1%s}; shift; perl -e 'alarm shift; exec @ARGV or exit 127' "$s" "$@"; }; fi
d=out/one-processor; f=fixtures/one-processor; mkdir -p $d
$f/build.sh $d > $d.fixture.log 2>&1 || { tail -5 $d.fixture.log; echo "the fixture did not build ($d.fixture.log)"; echo FAIL; exit 1; }
w=$d/app/app.wasm
if [ ! -f $w ] || [ ! $w -nt $d/turns.exe ] || [ -n "$(find rt bases/windows-x86 tools/build-app.sh target/release/lifter target/release/pisco $f/recipe.toml -newer $w -print 2>/dev/null | head -1)" ]; then
  env JOBS=${JOBS:-2} RECIPE=$f/recipe.toml tools/build-app.sh $d/turns.exe $d/app > $d/build.log 2>&1 || { tail -5 $d/build.log; echo "turns.exe did not lift or compile ($d/build.log)"; echo FAIL; exit 1; }
fi
for i in 1 2 3 4 5; do for clock in host 16667; do
  o=$d/$clock-$i.txt; unset SW_CLOCK; [ $clock = host ] || export SW_CLOCK=$clock
  SW_STRICT=1 timeout 60 node web/run-node.mjs $w $d/turns.exe > $o 2>&1; rc=$?
  [ $rc = 0 ] || { echo "turns FAIL (exit $rc: $o)"; tail -3 $o; echo FAIL; exit 1; }
  cmp -s <(tr -d '\r' < $o) $f/expected.txt || { echo "turns FAIL ($o is not $f/expected.txt)"; tr -d '\r' < $o | diff - $f/expected.txt | head -6 | cut -c1-200; echo FAIL; exit 1; }
done; done
echo "turns PASS (ten runs on two clocks: 80,000 holds of a lock made of a read and a write, never two at once; events, callbacks, a thread's end, longjmp)"; echo PASS
