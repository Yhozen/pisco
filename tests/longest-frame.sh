#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/longest-frame.sh: a recipe's [quirks] longest_frame (docs/spec/recipe.md#quirks), on fixtures/longest-frame:
# a program of our own that presents frames with Direct3D 11 and reads four clocks around six long ones.
# No game file: fixtures/longest-frame/build.sh builds it, tools/build-app.sh lifts it on base/windows-x86 (and, for
# one part, on base/windows-x64), and it runs strict in Node on the host's clock. Each part is said as PASS or FAIL:
# plain    built without a recipe: every clock moves by all of each long frame (fixtures/longest-frame/expected.txt)
# held     built with fixtures/longest-frame/held/recipe.toml, which says 50 ms: the frame in which the frame thread
#          waits, with no time-out, for a thread that sleeps 300 ms is 50 ms on the four clocks and for the thread
#          that slept, and so for one that waits in a select, whose time-out is the host's; the frames the frame thread itself sleeps, waits out or reads the clock through pass in full;
#          the clocks agree and none goes back (held/expected.txt)
# held64   the same as a 64-bit program (held64/recipe.toml): the same lines
# virtual  the 32-bit build on a virtual clock (SW_CLOCK): the quirk does nothing there, the lines are the plain ones
# Environment: MINGW (see build.sh), JOBS (compiles, default 2).
set -uo pipefail
root=$(cd "$(dirname "$0")/.." && pwd); cd "$root"
if ! command -v timeout > /dev/null; then timeout() { local s=${1%s}; shift; perl -e 'alarm shift; exec @ARGV or exit 127' "$s" "$@"; }; fi
d=out/longest-frame; f=fixtures/longest-frame; fail=0
result() { printf '%-8s %s%s\n' "$1" "$2" "${3:+ ($3)}"; [ "$2" = PASS ] || fail=1; }
mkdir -p $d
$f/build.sh $d > $d.fixture.log 2>&1 || { tail -5 $d.fixture.log; echo "the fixture did not build ($d.fixture.log)"; echo FAIL; exit 1; }
stale() { [ ! -f $1 ] || [ ! $1 -nt $d/frames.exe ] || [ -n "$(find rt bases/windows-x86 bases/windows-x64 tools/build-app.sh target/release/lifter target/release/pisco $f/held/recipe.toml $f/held64/recipe.toml -newer $1 -print 2>/dev/null | head -1)" ]; }
if stale $d/app/app.wasm; then
  env JOBS=${JOBS:-2} BASE=windows-x86 tools/build-app.sh $d/frames.exe $d/app > $d/build.log 2>&1 || { tail -5 $d/build.log; echo "frames.exe did not lift or compile ($d/build.log)"; echo FAIL; exit 1; }
fi
if stale $d/app-held/app.wasm; then
  env JOBS=${JOBS:-2} RECIPE=$f/held/recipe.toml tools/build-app.sh $d/frames.exe $d/app-held > $d/build-held.log 2>&1 || { tail -5 $d/build-held.log; echo "frames.exe did not lift or compile with its recipe ($d/build-held.log)"; echo FAIL; exit 1; }
fi
if stale $d/app-held64/app.wasm || [ ! $d/app-held64/app.wasm -nt $d/frames64.exe ] || [ $f/held64/recipe.toml -nt $d/app-held64/app.wasm ]; then
  env JOBS=${JOBS:-2} RECIPE=$f/held64/recipe.toml tools/build-app.sh $d/frames64.exe $d/app-held64 > $d/build-held64.log 2>&1 || { tail -5 $d/build-held64.log; echo "frames64.exe did not lift or compile with its recipe ($d/build-held64.log)"; echo FAIL; exit 1; }
fi
lines() { grep '^frames: ' "$1" | tr -d '\r'; }
# part <name> <app folder> <exe> <expected> <what a pass says> [VAR=value ...]
part() {
  local name=$1 app=$2 exe=$3 want=$4 says=$5 o=$d/$1.txt; shift 5
  env "$@" SW_STRICT=1 timeout 120 node web/run-node.mjs $d/$app/app.wasm $d/$exe > $o 2>&1; local rc=$?
  if [ $rc != 0 ]; then result $name FAIL "exit $rc: $o"
  elif ! cmp -s <(lines $o) $want; then result $name FAIL "prints otherwise than $want: $o"; diff <(lines $o) $want | head -4 | cut -c1-300
  else result $name PASS "$says"; fi
}
part plain app frames.exe $f/expected.txt "$(wc -l < $f/expected.txt | tr -d ' ') lines: every clock moves by all of each long frame"
part held app-held frames.exe $f/held/expected.txt "a frame of 300 ms the frame thread did not ask for is 50 ms on four clocks and for another thread; what it sleeps, waits out or reads through passes; no clock goes back"
part held64 app-held64 frames64.exe $f/held/expected.txt "a 64-bit program: the same lines"
part virtual app-held frames.exe $f/expected.txt "on a virtual clock the quirk does nothing" SW_CLOCK=16667
[ $fail = 0 ] && echo PASS || echo FAIL; exit $fail
