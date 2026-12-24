#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/gfx/d3d9-interval.sh: Direct3D 9's Present waits for the display as the app asked when its device was made
# or reset (D3DPRESENT_PARAMETERS' PresentationInterval), on fixtures/d3d9's interval.c: a program of our own that
# makes its device with ONE and presents, resets it once for each interval, presents empty frames for half a second
# each time and says how many of the display's vertical blanks (1/60 s) a frame took, to the nearest whole one;
# then frames it sleeps 18 ms in, frames it sleeps 60 ms in, and quick ones after those.
# It says the display's mode first: the one its full-screen device set (640x480), from the device and from the adapter.
# No game file: fixtures/d3d9/build.sh builds it, tools/build-app.sh lifts it, and it runs strict in Node with the
# null GPU. The runtime says at its end what the presents waited for (SW_D3D9_STATS=1: for a refresh of a page's
# display, or by the clock), and each part reads that too. Each part is said as PASS or FAIL:
# asked    on the host's clock: one for the device as it was made, none for D3DPRESENT_INTERVAL_IMMEDIATE, one for
#          DEFAULT and ONE, two, three and four for TWO, THREE and FOUR; one for the frames of 18 ms: a frame later
#          than its blank is shown at once (on a display it would be every second blank); four for those of
#          60 ms, and one again for the quick ones after them: the blanks are counted again from a late frame (not
#          from where they were, which would let the quick ones through without a wait)
# forced   built with fixtures/d3d9/forced/recipe.toml ([quirks] vsync = "forced"): one, whatever it asked
# off      SW_PACE=off: none; the frames of 18 ms are their own time. No present waited
# virtual  on a virtual clock (SW_CLOCK=16667) a frame is its time already and nothing waits: one for all, two for
#          the frames it sleeps in. No present waited: the counts alone would be the same if one had, the
#          program's clock being the virtual one
# chrome   in headless Chrome, whose page counts its display's refreshes (60 a second there) and gives each frame
#          one (web/gpu/refresh.js): the presents waited for the refresh the page said (rt/gpu_ring.c
#          rt_gpu_refresh_wait: 30 of them at least, by the runtime's own count; the page's holding alone gives
#          the rest of what is read here). The page held the frames of TWO, THREE and FOUR for theirs, and by its own count
#          showed them two, three and four refreshes after the one before (its `gpu refreshes` line: most of each;
#          a page late for a refresh shows that frame one later). By the program's clock, the counts of `asked` or
#          one more: Chrome without a GPU, on a machine busy with other work, leaves refreshes out, and a frame of
#          three then takes the time of four; never less than asked. The frames of IMMEDIATE, which wait for
#          nothing, take what Chrome's software GPU takes to draw them: none or one. Then with &pace=clock, where
#          the page counts no refreshes: the counts by the clock, nothing held, and no present waited for a refresh.
#          Skipped without Chrome (CHROME)
# pipe     not about the display: the Node host's own output. The program run with every call traced (SW_TRACE=2,
#          a thousand lines) into pipes whose reader is busy for 3 s (tests/busy-reader.mjs): it ends with exit
#          code 0 and the reader gets every byte a file gets. (A write to a full pipe failed: a run under
#          tools/perf/frames.mjs on a loaded machine ended with exit code 121 after its session was done.)
# Environment: MINGW (see fixtures/d3d9/build.sh), JOBS (compiles, default 2), CHROME.
set -uo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd); cd "$root"
if ! command -v timeout > /dev/null; then timeout() { local s=${1%s}; shift; perl -e 'alarm shift; exec @ARGV or exit 127' "$s" "$@"; }; fi
d=out/d3d9; f=fixtures/d3d9; fail=0; exe=$d/d3d9interval.exe
result() { printf '%-8s %s%s\n' "$1" "$2" "${3:+ ($3)}"; [ "$2" = PASS ] || fail=1; }
mkdir -p $d
$f/build.sh $d > $d.fixture.log 2>&1 || { tail -5 $d.fixture.log; echo "the fixture did not build ($d.fixture.log)"; echo FAIL; exit 1; }
stale() { [ ! -f $1 ] || [ ! $1 -nt $exe ] || [ -n "$(find rt bases/windows-x86 tools/build-app.sh target/release/lifter target/release/pisco $f/forced/recipe.toml -newer $1 -print 2>/dev/null | head -1)" ]; }
if stale $d/interval/app.wasm; then
  env JOBS=${JOBS:-2} tools/build-app.sh $exe $d/interval > $d/interval.build.log 2>&1 || { tail -5 $d/interval.build.log; echo "d3d9interval.exe did not lift or compile ($d/interval.build.log)"; echo FAIL; exit 1; }
fi
if stale $d/interval-forced/app.wasm; then
  env JOBS=${JOBS:-2} RECIPE=$f/forced/recipe.toml tools/build-app.sh $exe $d/interval-forced > $d/interval-forced.build.log 2>&1 || { tail -5 $d/interval-forced.build.log; echo "d3d9interval.exe did not lift or compile with its recipe ($d/interval-forced.build.log)"; echo FAIL; exit 1; }
fi
# the blanks a frame took in each of the program's ten runs, in its order, on one line
blanks() { grep '^d3d9interval: .*: a frame every ' "$1" | tr -d '\r' | sed 's/.*a frame every \([0-9]*\) of.*/\1/' | tr '\n' ' ' | sed 's/ $//'; }
# what the presents waited for, as the runtime says at its end: "<for a refresh> <late for theirs> <by the clock>"
waits() { sed -n "s/^pisco: Direct3D 9: of the presents that wait for the display, \\([0-9]*\\) waited for a refresh of the page's, \\([0-9]*\\) were late for theirs and did not, \\([0-9]*\\) waited by the clock\$/\\1 \\2 \\3/p" "$1" | tr -d '\r' | tail -1; }
# part <name> <app folder> <the ten counts> <presents that waited by the clock: "some" or "none"> <what a pass says> [VAR=value ...]
part() {
  local name=$1 app=$2 want=$3 clock=$4 says=$5 o=$d/interval.$1.txt; shift 5
  env "$@" SW_STRICT=1 SW_D3D9_STATS=1 timeout 60 node web/run-node.mjs $d/$app/app.wasm $exe > $o 2>&1; local rc=$?
  local got w; got=$(blanks $o); w=$(waits $o)
  if [ $rc != 0 ]; then result $name FAIL "exit $rc: $o"
  elif ! grep -q '^d3d9interval: done' $o; then result $name FAIL "it did not come to its end: $o"
  elif [ "$got" != "$want" ]; then result $name FAIL "the blanks a frame took were $got, not $want: $o"
  elif ! grep -q "^d3d9interval: the display's mode 640x480 (the adapter's 640x480), the back buffer 640x480" $o; then result $name FAIL "the display's mode is not the one its full-screen device set: $(grep "^d3d9interval: the display's mode" $o | tr -d '\r'): $o"
  elif [ -z "$w" ]; then result $name FAIL "the runtime did not say what its presents waited for: $o"
  elif [ "${w% *}" != "0 0" ]; then result $name FAIL "presents waited for a page's refresh where there is no page (for one, late, by the clock: $w): $o"
  elif [ $clock = some ] && [ "${w##* }" -lt 60 ]; then result $name FAIL "${w##* } presents waited by the clock, not 60 and more: $o"
  elif [ $clock = none ] && [ "${w##* }" != 0 ]; then result $name FAIL "${w##* } presents waited by the clock, where none waits: $o"
  else result $name PASS "$says"; fi
}
part asked interval "1 0 1 1 2 3 4 1 4 1" some "the device as it was made waits for one blank; IMMEDIATE does not wait; DEFAULT and ONE wait for one blank, TWO, THREE and FOUR for theirs; a frame later than its blank is shown at once, and the quick ones after slow ones wait again"
part forced interval-forced "1 1 1 1 1 1 1 1 4 1" some "with [quirks] vsync = \"forced\" every present waits for one blank, whatever was asked"
part off interval "0 0 0 0 0 0 0 1 4 0" none "SW_PACE=off: nothing waits" SW_PACE=off
part virtual interval "1 1 1 1 1 1 1 2 5 1" none "on a virtual clock a frame is its time and nothing waits" SW_CLOCK=16667
# chrome: the same ten counts on the page's refreshes, then by the clock
chrome=${CHROME:-}; [ -n "$chrome" ] || { [ "$(uname)" = Darwin ] && chrome="/Applications/Google Chrome.app/Contents/MacOS/Google Chrome" || chrome=google-chrome; }
if [ ! -x "$chrome" ] && ! command -v "$chrome" > /dev/null; then echo "chrome   skipped (no $chrome)"
else
  # apart <output> <two> <three> <four>: the page showed at least that many frames two, three and four refreshes after the one before
  apart() {
    sed -n 's/^gpu refreshes: .* frames shown after \(.*\) refreshes; .*$/\1/p' "$1" | tail -1 | tr ',' '\n' |
      awk -F': *' -v two="$2" -v three="$3" -v four="$4" '{ gsub(/[ +]/, "", $1); n[$1] = $2 } END { exit !(n[2] >= two && n[3] >= three && n[4] >= four) }'
  }
  # in_chrome <name> <page options> <presents the page must have held: "some" or "none">
  in_chrome() {
    local o=$d/interval.$1.txt held w
    CHROME="$chrome" PAGE="$2" SW_STRICT=1 SW_D3D9_STATS=1 TIMEOUT=90 timeout 120 node tools/run-chrome.mjs $d/interval/app.wasm $exe > $o 2>&1; local rc=$?
    held=$(sed -n 's/^gpu refreshes: .*; \([0-9]*\) held for a later refresh$/\1/p' $o | tail -1); w=$(waits $o)
    if [ $rc != 0 ]; then echo "exit $rc: $o"
    elif ! grep -q '^d3d9interval: done' $o; then echo "it did not come to its end: $o"
    elif [[ ! "$(blanks $o)" =~ ^[12]\ [01]\ [12]\ [12]\ [23]\ [34]\ [45]\ [12]\ [45]\ [12]$ ]]; then echo "the blanks a frame took were $(blanks $o), not 1, 0 or 1, then 1 1 2 3 4 1 4 1, or one more: $o"
    elif [ -z "$held" ]; then echo "the page did not say what it held (gpu refreshes): $o"
    elif [ -z "$w" ]; then echo "the runtime did not say what its presents waited for: $o"
    elif [ "$3" = some ] && [ "${w%% *}" -lt 30 ]; then echo "${w%% *} presents waited for a refresh of the page's, not 30 and more (for one, late, by the clock: $w): $o"
    elif [ "$3" = none ] && { [ "${w% *}" != "0 0" ] || [ "${w##* }" -lt 30 ]; }; then echo "with pace=clock the presents waited for a refresh, or fewer than 30 by the clock (for one, late, by the clock: $w): $o"
    elif [ "$3" = some ] && [ "$held" -lt 10 ]; then echo "the page held $held presents for a later refresh, not the 33 of TWO, THREE and FOUR or near it: $o"
    elif [ "$3" = some ] && ! apart "$o" 12 8 6; then echo "the page showed too few frames two, three and four refreshes after the one before (12, 8 and 6 at least, of 15, 10 and 8): $(sed -n 's/^gpu refreshes: \(.*\)$/\1/p' $o | tail -1): $o"
    elif [ "$3" = none ] && [ "$held" != 0 ]; then echo "the page held $held presents though it counts no refreshes: $o"
    else return 0; fi
    return 1
  }
  if why=$(in_chrome chrome '' some) && why=$(in_chrome chrome-clock 'pace=clock' none); then
    w=$(waits $d/interval.chrome.txt)
    result chrome PASS "on the page's refreshes, blanks a frame $(blanks $d/interval.chrome.txt): $(sed -n 's/^gpu refreshes: \(.*\)$/\1/p' $d/interval.chrome.txt | tail -1); ${w%% *} presents waited for their refresh, ${w##* } by the clock; by the clock (pace=clock) $(blanks $d/interval.chrome-clock.txt), nothing held"
  else result chrome FAIL "$why"; fi
fi
# pipe: the bytes and lines a file gets (the times in the trace's lines aside: counted, not compared), then through busy pipes
SW_TRACE=2 SW_CLOCK=16667 timeout 60 node web/run-node.mjs $d/interval/app.wasm $exe > $d/interval.file.txt 2>&1
want="exit 0; $(wc -c < $d/interval.file.txt | tr -d ' ') bytes, $(wc -l < $d/interval.file.txt | tr -d ' ') lines"
got=$(SW_TRACE=2 SW_CLOCK=16667 timeout 60 node tests/busy-reader.mjs node web/run-node.mjs $d/interval/app.wasm $exe 2>&1 | tail -1)
if [ "$got" = "$want" ] && [ "$(wc -l < $d/interval.file.txt)" -gt 500 ]; then result pipe PASS "a reader busy for 3 s gets all $(wc -l < $d/interval.file.txt | tr -d ' ') lines, and the run ends with exit code 0"
else result pipe FAIL "through pipes: $got; into a file: $want"; fi
[ $fail = 0 ] && echo PASS || echo FAIL; exit $fail
