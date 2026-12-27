#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/user-folders.sh: what a Windows program writes under its user's folders is kept between runs
# (docs/spec/platforms/windows.md#what-is-kept, rt/vfs.c), on fixtures/user-folders: a program of our own that
# counts its runs in the folders the shell names (application data, documents, saved games, the profile), writes a
# save of 300,000 bytes beside the last one and renames it over it, deletes a note, leaves a file open as it quits,
# reads the time of a file the run before wrote (it must be the time it had then, and later than the program's own),
# adds a line to a file it opens for writing without emptying it,
# and writes into the folder for temporary files and the profile's Temp. No game file: fixtures/user-folders/build.sh
# builds it for both widths, tools/build-app.sh lifts it on base/windows-x86 and base/windows-x64. It runs three
# times in a row with one store; each run must print fixtures/user-folders/expected/<bits>.<run>.txt: the second and
# third find what the run before wrote, whole, and never a temporary file. Each part is said as PASS or FAIL:
# node    strict in Node with SW_SAVES=<folder>: the three runs' lines, and the folder holds the files of the user's
#         folders under @c/ and no temporary file
#         then a fourth run with SW_TRACE=1: the only kept file copied into the app's memory is the one opened for
#         writing (rt/vfs.c reads the others from the host as the app reads them)
#         then a run started in the profile, whose files are kept for that too: still no temporary file
# chrome  in headless Chrome, one browser profile and one port for the three runs (OPFS belongs to the origin): the
#         three runs' lines; then tests/failed-store.mjs: a save that the browser has no room for is told to the player
# USERFOLDERS_PARTS=node,chrome chooses the parts (default both). A run where no part ran is a FAIL.
# Environment: MINGW (see build.sh), JOBS (compiles, default 2), CHROME.
set -uo pipefail
root=$(cd "$(dirname "$0")/.." && pwd); cd "$root"
if ! command -v timeout > /dev/null; then timeout() { local s=${1%s}; shift; perl -e 'alarm shift; exec @ARGV or exit 127' "$s" "$@"; }; fi
d=out/user-folders; f=fixtures/user-folders; fail=0; ran=0
parts=${USERFOLDERS_PARTS:-node,chrome}
has() { case ",$parts," in *",$1,"*) return 0;; esac; return 1; }
for x in ${parts//,/ }; do case $x in node|chrome) ;; *) echo "USERFOLDERS_PARTS: no part $x (node, chrome)"; echo FAIL; exit 1;; esac; done
result() { printf '%-6s %-3s %s%s\n' "$1" "$2" "$3" "${4:+ ($4)}"; [ "$3" = PASS ] || fail=1; }
mkdir -p $d
$f/build.sh $d > $d.fixture.log 2>&1 || { tail -5 $d.fixture.log; echo "the fixture did not build ($d.fixture.log)"; echo FAIL; exit 1; }
for b in 32 64; do
  [ $b = 32 ] && { exe=folders.exe; base=windows-x86; } || { exe=folders64.exe; base=windows-x64; }
  app=$d/app$b/app.wasm
  if [ ! -f $app ] || [ ! $app -nt $d/$exe ] || [ -n "$(find rt bases/$base tools/build-app.sh target/release/lifter -newer $app -print 2>/dev/null | head -1)" ]; then
    env JOBS=${JOBS:-2} BASE=$base tools/build-app.sh $d/$exe $d/app$b > $d/build$b.log 2>&1 || { tail -5 $d/build$b.log; echo "$exe did not lift or compile ($d/build$b.log)"; echo FAIL; exit 1; }
  fi
done
lines() { grep '^folders: ' "$1" | tr -d '\r'; }
# three <part> <bits> <what a pass says> <command that runs the app once, its output to stdout>: the three runs
three() {
  local part=$1 b=$2 says=$3 run; shift 3
  for run in 1 2 3; do
    local o=$d/$part$b.$run.txt want=$f/expected/$b.$run.txt
    "$@" > $o 2>&1; local rc=$?
    if [ $rc != 0 ]; then result $part $b FAIL "run $run: exit $rc: $o"; return 1; fi
    if ! cmp -s <(lines $o) $want; then result $part $b FAIL "run $run prints otherwise than $want: $o"; diff <(lines $o) $want | head -4 | cut -c1-200; return 1; fi
  done
  return 0
}
if has node; then
  ran=1
  for b in 32 64; do
    [ $b = 32 ] && exe=folders.exe || exe=folders64.exe
    s=$d/saves$b; rm -rf $s
    node_run() { SW_SAVES=$s SW_STRICT=1 timeout 120 node web/run-node.mjs $d/app$b/app.wasm $d/$exe; }
    if three node $b "" node_run; then
      kept=$(cd $s && find . -type f | sort | tr '\n' ' ')
      if echo "$kept" | grep -q -i -e 'temp' -e 'slot.tmp' -e 'note-[12]\.txt'; then result node $b FAIL "the folder holds a file that is not to be kept: $kept"
      elif [ "$(cd $s && find . -type f -path './@c/*' | wc -l | tr -d ' ')" != 11 ] || [ "$(cd $s && find . -type f | wc -l | tr -d ' ')" != 11 ]; then result node $b FAIL "the folder does not hold 11 files under @c: $kept"
      elif [ "$(cat "$(find $s -name slot.sav)" | wc -c | tr -d ' ')" != 300000 ]; then result node $b FAIL "slot.sav is not 300,000 bytes in $s"
      else
        # a fourth run, traced: of the kept files only log.txt, opened for writing and not emptied, is copied into the
        # app's memory; the save of 300,000 bytes is read from the host and replaced, never copied
        copied=$(SW_TRACE=1 SW_SAVES=$s SW_STRICT=1 timeout 120 node web/run-node.mjs $d/app$b/app.wasm $d/$exe 2>&1 | grep -a 'is copied into memory' | sed 's/.*vfs: //' | tr '\n' ';')
        up=$([ $b = 32 ] && echo 'C:\Documents and Settings\player' || echo 'C:\Users\player'); rm -rf $s-up
        SW_CWD=$up SW_SAVES=$s-up timeout 120 node web/run-node.mjs $d/app$b/app.wasm $d/$exe > $d/up$b.txt 2>&1
        [ -n "$(find $s-up -name slot.sav)" ] && [ -z "$(find $s-up -ipath '*temp*')" ] || { result node $b FAIL "started in $up, it keeps: $(cd $s-up && find . -type f | tr '\n' ' ')"; continue; }
        case "$copied" in
          *"log.txt is copied into memory (18 bytes);") [ "$(echo "$copied" | tr ';' '\n' | grep -c .)" = 1 ] && result node $b PASS "three runs: each found the run before's counts in five folders, its save of 300,000 bytes whole, its open file; a file's time as it was; the note deleted and no temporary file kept; 11 files in the folder; in a fourth run only log.txt was copied into the app's memory" || result node $b FAIL "more than log.txt was copied into the app's memory: $copied";;
          *) result node $b FAIL "log.txt was not the kept file copied into the app's memory: ${copied:-none}";;
        esac
      fi
    fi
  done
fi
if has chrome; then
  chrome=${CHROME:-}; [ -n "$chrome" ] || { [ "$(uname)" = Darwin ] && chrome="/Applications/Google Chrome.app/Contents/MacOS/Google Chrome" || chrome=google-chrome; }
  if [ ! -x "$chrome" ] && ! command -v "$chrome" > /dev/null; then echo "chrome: skipped (no $chrome)"
  else
    ran=1; port=$((8000 + RANDOM % 900))
    for b in 32 64; do
      [ $b = 32 ] && exe=folders.exe || exe=folders64.exe
      prof=$d/profile$b; rm -rf $prof; port=$((port + 1))
      chrome_run() { CHROME="$chrome" SW_STRICT=1 SW_CLOCK=16667 TIMEOUT=120 CHROME_PROFILE=$prof PORT=$port timeout 180 node tools/run-chrome.mjs $d/app$b/app.wasm $d/$exe; }
      if three chrome $b "" chrome_run; then
        if grep -q '^page exception' $d/chrome$b.[123].txt; then result chrome $b FAIL "an exception in the page: $(grep -h -m1 '^page exception' $d/chrome$b.[123].txt | cut -c1-160)"
        else result chrome $b PASS "three runs in one browser profile: the same lines; $(grep -c '^storage: saved ' $d/chrome$b.3.txt) files stored by the third run"; fi
      fi
      rm -rf $prof
    done
    CHROME="$chrome" timeout 240 node tests/failed-store.mjs $d/app32/app.wasm $d/folders.exe $f/expected/32.2.txt > $d/failed-store.txt 2>&1 \
      && result chrome 32 PASS "$(tail -1 $d/failed-store.txt)" || result chrome 32 FAIL "a save with no room: $(grep -m1 FAIL $d/failed-store.txt): $d/failed-store.txt"
  fi
fi
[ $ran = 1 ] || { echo "no part ran"; fail=1; }
[ $fail = 0 ] && echo PASS || echo FAIL; exit $fail
