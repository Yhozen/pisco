#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/regress.sh [names...]: rebuilds the regression apps against the current runtime and runs them in Node.
# Names: hello threads cxx dll switch xcl sf (default: all). Logs: out/regress-<name>.{build,run}.log.
# Expected: every [PASS] line of hello / threads / cxx / dll / switch (MSVC's forms of a switch, fixtures/switch); XCL's test app 46 of 50 in Node (the 4 checks that
# read pixels back need the WebGPU back end: tests/gfx/xcl.sh runs it in Chrome); Stockfish's bench 2,497,913 nodes.
# WIDTH=wasm64 HIGH_HEAP=1: built with the heap above 4 GiB (docs/memory.md), into out/regress-<name>-high.
# Environment: SF (Stockfish 19's Windows exe, default ~/untrusted/stockfish19/stockfish/stockfish-windows-x86-64-universal.exe)
set -uo pipefail
root=$(cd "$(dirname "$0")/.." && pwd); cd "$root"
SF=${SF:-$HOME/untrusted/stockfish19/stockfish/stockfish-windows-x86-64-universal.exe}
# an app: its exe, arguments, base, and the DLLs it loads itself (tools/build-app.sh LOAD). (Not arrays by name: macOS's bash 3.2 has none)
app() {
  exe= args= load= base=windows-x64
  case $1 in
    hello|threads) exe=fixtures/$1/target/x86_64-pc-windows-msvc/release/$1.exe ;;
    cxx) exe=fixtures/cxx/eh.exe ;;
    dll) exe=fixtures/dll/game/title.exe; load="fixtures/dll/game/plugin.dll=plugin.dll fixtures/dll/game/later.dll=later.dll" ;;
    switch) exe=fixtures/switch/switch.exe ;;
    xcl) exe=out/xcltitle-game/xcl_testtitle.exe; args=--hello; base=xbox-series ;;
    sf) exe=$SF; args=bench ;;
    *) return 1 ;;
  esac
}
names=${*:-hello threads cxx dll switch xcl sf}; fail=0; ran=0
for n in $names; do
  app $n || { echo "$n: no such app"; fail=1; continue; }
  o=out/regress-$n${HIGH_HEAP:+-high}   # (tools/build-app.sh reads WIDTH and HIGH_HEAP too)
  if [ ! -f "$exe" ]; then echo "$n: $exe missing, skipped"; continue; fi
  ran=1
  if ! LOAD=$load BASE=$base tools/build-app.sh "$exe" "$o" > "$o.build.log" 2>&1; then echo "$n: build failed (see $o.build.log)"; fail=1; continue; fi
  timeout 1800 node web/run-node.mjs "$o/app.wasm" "$exe" $args > "$o.run.log" 2>&1; code=$?
  pass=$(grep -c '^\[PASS\]' "$o.run.log"); bad=$(grep -c '^\[FAIL\]' "$o.run.log")
  case $n in
    sf) nodes=$(grep -o 'Nodes searched *: *[0-9]*' "$o.run.log" | grep -o '[0-9]*$'); nps=$(grep -o 'Nodes/second *: *[0-9]*' "$o.run.log" | grep -o '[0-9]*$')
        if [ "$nodes" = 2497913 ]; then echo "sf: $nodes nodes ($nps nodes/s)"; else echo "sf: FAILED ($nodes nodes, exit $code)"; fail=1; fi ;;
    xcl) echo "xcl: $pass passed, $bad failed in Node (exit $code; 4 pixel checks need WebGPU)"; [ "$pass" -ge 46 ] || fail=1 ;;
    # (and every table the lifter recovered, read again from the file by MSVC's layout: tools/check-tables.py)
    switch) chk=$(python3 tools/check-tables.py "$exe" "$o"/app*.c 2>&1); ok=$?
        echo "$n: $pass passed, $bad failed (exit $code); tables: $(tail -1 <<<"$chk")"
        { [ "$bad" = 0 ] && [ "$code" = 0 ] && [ "$pass" -gt 0 ] && [ "$ok" = 0 ] && ! grep -q '^missing' <<<"$chk"; } || { fail=1; echo "$chk"; } ;;
    *) echo "$n: $pass passed, $bad failed (exit $code)"; { [ "$bad" = 0 ] && [ "$code" = 0 ] && [ "$pass" -gt 0 ]; } || fail=1 ;;
  esac
done
[ $ran = 1 ] || { echo "none of the apps is there: nothing ran (tests/run.sh build makes them)"; fail=1; }
exit $fail
