#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/registry-kept.sh: what a Windows program changes under HKEY_CURRENT_USER is there in its next run
# (docs/spec/platforms/windows.md#the-registry, rt/windows/registry.c), on fixtures/registry-kept: a program of our own
# that writes over a value it was given (SW_REGISTRY), deletes others, makes a key, and says what it finds. No game
# file: built for both widths, lifted on base/windows-x86 and base/windows-x64, run three times in a row with one
# store; each run must print fixtures/registry-kept/expected/<run>.txt, the same for both. Each part is PASS or FAIL:
# node    strict in Node with SW_SAVES=<folder>: the three runs' lines, and the folder holds one file, the registry's,
#         under @registry/, without the value run 2 wrote back to what it was given; without SW_SAVES a second run is as the first; a run ended from outside (kill) a few
#         seconds after 60 writes in a row has kept them, stored once; the same on a virtual clock
# chrome  in headless Chrome, one browser profile and one port for the three runs (OPFS belongs to the origin)
# REGISTRY_PARTS=node,chrome chooses the parts (default both). A run where no part ran is a FAIL.
# Environment: MINGW (see build.sh), JOBS (compiles, default 2), CHROME.
set -uo pipefail
root=$(cd "$(dirname "$0")/.." && pwd); cd "$root"
if ! command -v timeout > /dev/null; then timeout() { local s=${1%s}; shift; perl -e 'alarm shift; exec @ARGV or exit 127' "$s" "$@"; }; fi
d=out/registry-kept; f=fixtures/registry-kept; fail=0; ran=0
parts=${REGISTRY_PARTS:-node,chrome}
has() { case ",$parts," in *",$1,"*) return 0;; esac; return 1; }
for x in ${parts//,/ }; do case $x in node|chrome) ;; *) echo "REGISTRY_PARTS: no part $x (node, chrome)"; echo FAIL; exit 1;; esac; done
result() { printf '%-6s %-3s %s%s\n' "$1" "$2" "$3" "${4:+ ($4)}"; [ "$3" = PASS ] || fail=1; }
mkdir -p $d
$f/build.sh $d > $d.fixture.log 2>&1 || { tail -5 $d.fixture.log; echo "the fixture did not build ($d.fixture.log)"; echo FAIL; exit 1; }
for b in 32 64; do
  [ $b = 32 ] && { exe=keys.exe; base=windows-x86; } || { exe=keys64.exe; base=windows-x64; }
  app=$d/app$b/app.wasm
  if [ ! -f $app ] || [ ! $app -nt $d/$exe ] || [ -n "$(find rt bases/$base tools/build-app.sh target/release/lifter -newer $app -print 2>/dev/null | head -1)" ]; then
    env JOBS=${JOBS:-2} BASE=$base tools/build-app.sh $d/$exe $d/app$b > $d/build$b.log 2>&1 || { tail -5 $d/build$b.log; echo "$exe did not lift or compile ($d/build$b.log)"; echo FAIL; exit 1; }
  fi
done
k='HKEY_CURRENT_USER\Software\PISCO\kept'
export SW_REGISTRY
SW_REGISTRY=$(printf '%s\t%s\t%s\t%s\n' "$k" Given dword 1  "$k" Text sz 'as given'  "$k" Gone dword 5  "$k" Left dword 6  "$k\\Old" A dword 1  "$k\\Old\\Inner" B sz b)
lines() { grep '^keys: ' "$1" | tr -d '\r'; }
# three <part> <bits> <command that runs the app once, its output to stdout>: the three runs
three() {
  local part=$1 b=$2 run; shift 2
  for run in 1 2 3; do
    local o=$d/$part$b.$run.txt want=$f/expected/$run.txt
    "$@" > $o 2>&1; local rc=$?
    if [ $rc != 0 ]; then result $part $b FAIL "run $run: exit $rc: $o"; return 1; fi
    if ! cmp -s <(lines $o) $want; then result $part $b FAIL "run $run prints otherwise than $want: $o"; diff <(lines $o) $want | head -4 | cut -c1-200; return 1; fi
  done
  return 0
}
stored() { grep -a -c 'registry: what the app changed is kept' "$1"; }
if has node; then
  ran=1
  for b in 32 64; do
    [ $b = 32 ] && exe=keys.exe || exe=keys64.exe
    s=$PWD/$d/saves$b; [ ! -e $s ] || rm -r $s
    node_run() { SW_SAVES=$s SW_STRICT=1 timeout 120 node web/run-node.mjs $d/app$b/app.wasm $d/$exe "$@"; }
    three node $b node_run || continue
    kept=$(cd $s && find . -type f | tr '\n' ' ')
    [ "$kept" = "./@registry/current-user.txt " ] || { result node $b FAIL "the folder of saves holds: $kept"; continue; }
    # (run 2 wrote it back to what it was given: no difference any more, so the file does not name it)
    ! grep -q $'\tGiven\t' $s/@registry/current-user.txt && grep -q $'\tText\t' $s/@registry/current-user.txt || { result node $b FAIL "a value written back to what it was given is still kept: $s"; continue; }
    SW_STRICT=1 timeout 120 node web/run-node.mjs $d/app$b/app.wasm $d/$exe > $d/none$b.txt 2>&1; SW_STRICT=1 timeout 120 node web/run-node.mjs $d/app$b/app.wasm $d/$exe > $d/none$b.txt 2>&1
    cmp -s <(lines $d/none$b.txt) $f/expected/1.txt || { result node $b FAIL "without SW_SAVES a second run is not as the first: $d/none$b.txt"; continue; }
    # ended from outside, on the host's clock: 60 values in a row, stored once, within three seconds
    : > $d/wait$b.txt   # (an earlier run's line is not this one's)
    SW_TRACE=1 SW_SAVES=$s SW_STRICT=1 node web/run-node.mjs $d/app$b/app.wasm $d/$exe wait > $d/wait$b.txt 2>&1 & p=$!
    for _ in $(seq 100); do [ "$(stored $d/wait$b.txt)" = 0 ] || break; sleep 0.1; done
    sleep 2; kill -9 $p; wait $p 2> /dev/null; n=$(stored $d/wait$b.txt)
    [ "$n" = 1 ] || { result node $b FAIL "60 values in a row were stored $n times: $d/wait$b.txt"; continue; }
    node_run > $d/after$b.txt 2>&1; grep -q '^keys: Many59 = 59' $d/after$b.txt || { result node $b FAIL "the 60 values of a run ended from outside are not there: $d/after$b.txt"; continue; }
    # on a virtual clock: 9 sleeps of 100 ms are too few, 11 are enough, and it is stored once
    early() { SW_CLOCK=16667 SW_TRACE=1 node_run steps $1 2>&1 | tr -d '\r' | sed '/^keys: the end/,$d' | grep -a -c 'registry: what the app changed is kept'; }   # (before the process's end)
    n9=$(early 9); n11=$(early 11)
    [ "$n9 $n11" = "0 1" ] || { result node $b FAIL "on a virtual clock stored $n9 times after 0.9 s and $n11 after 1.1 s, not 0 and 1"; continue; }
    result node $b PASS "three runs: what each changed is there in the next, what it deleted is not, in one file of $(wc -c < $s/@registry/current-user.txt | tr -d ' ') bytes; 60 values in a row stored once, a second later, though the run was killed; the same on a virtual clock"
  done
fi
if has chrome; then
  chrome=${CHROME:-}; [ -n "$chrome" ] || { [ "$(uname)" = Darwin ] && chrome="/Applications/Google Chrome.app/Contents/MacOS/Google Chrome" || chrome=google-chrome; }
  if [ ! -x "$chrome" ] && ! command -v "$chrome" > /dev/null; then echo "chrome: skipped (no $chrome)"
  else
    ran=1; port=$((8000 + RANDOM % 900))
    for b in 32 64; do
      [ $b = 32 ] && exe=keys.exe || exe=keys64.exe
      prof=$PWD/$d/profile$b; [ ! -e $prof ] || rm -r $prof; port=$((port + 1))
      chrome_run() { CHROME="$chrome" SW_STRICT=1 TIMEOUT=120 CHROME_PROFILE=$prof PORT=$port timeout 180 node tools/run-chrome.mjs $d/app$b/app.wasm $d/$exe; }
      if three chrome $b chrome_run; then
        if grep -q '^page exception' $d/chrome$b.[123].txt; then result chrome $b FAIL "an exception in the page: $(grep -h -m1 '^page exception' $d/chrome$b.[123].txt | cut -c1-160)"
        else result chrome $b PASS "three runs in one browser profile: the same lines"; fi
      fi
      [ ! -e $prof ] || rm -r $prof
    done
  fi
fi
[ $ran = 1 ] || { echo "no part ran"; fail=1; }
[ $fail = 0 ] && echo PASS || echo FAIL; exit $fail
