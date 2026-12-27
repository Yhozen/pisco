#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/run.sh chromeends: tools/run-chrome.mjs leaves no Chrome and no temporary profile behind, however it ends. A page
# that prints a line every 20 ms (a data: address, so nothing is built and no server runs) is ended in five ways, and
# one run has no Chrome to start:
#   duration  by itself, after DURATION
#   head      its output is closed after three lines (`| head -3`): a line written after that is an error, EPIPE
#   term, hup by SIGTERM and by SIGHUP (a closed terminal)
#   chrome    its Chrome is ended first, by a signal
#   missing   CHROME names no program: said in a line, status 1
# Each run has a TMPDIR of its own: after it no process may have that folder in its command line, and the folder must be
# empty (hidden files and the folders Chrome makes there itself on Linux count too). Another Chrome, started here with a
# profile outside that folder, must be alive at the end: run-chrome ends its own only. Skipped without Chrome. Environment: CHROME.
set -uo pipefail
root=$(cd "$(dirname "$0")/.." && pwd); cd "$root"
chrome=${CHROME:-}; [ -n "$chrome" ] || { [ "$(uname)" = Darwin ] && chrome="/Applications/Google Chrome.app/Contents/MacOS/Google Chrome" || chrome=google-chrome; }
if [ ! -x "$chrome" ] && ! command -v "$chrome" > /dev/null; then echo "skipped: no $chrome"; exit 0; fi
export CHROME="$chrome" TIMEOUT=60 URL='data:text/html,<script>let n = 0; setInterval(() => console.log("line " + ++n), 20)</script>'
d=$(mktemp -d "${TMPDIR:-/tmp}/chrome-ends.XXXXXX"); d=$(cd "$d" && pwd -P); other=
of() { ps -axww -o pid=,command= | grep -F -- "--user-data-dir=$1" | grep -v -e grep -e run-chrome | awk '{ print $1 }'; }   # the processes of a profile under $1
clean() { for p in $(of "$d/"); do kill -9 $p 2>/dev/null; done; wait 2>/dev/null; rm -rf "$d"; }; trap clean EXIT
wrong=0; said=
mkdir "$d/other"; "$chrome" --headless=new --no-sandbox --no-first-run --user-data-dir="$d/other" about:blank > /dev/null 2>&1 & other=$!
lines() { for i in $(seq 1 300); do [ "$(grep -c '^line ' "$1" 2>/dev/null)" -ge 3 ] && return; sleep 0.1; done; echo "$2: the page printed nothing in 30 s"; wrong=1; }
check() { # check <way>: what is left a moment after run-chrome has ended (Chrome's helpers end just after it)
  local left files; for i in 1 2 3 4 5 6 7 8 9 10; do left=$(of "$d/$1/" | wc -l | tr -d ' '); [ "$left" = 0 ] && break; sleep 0.2; done
  files=$(ls -A "$d/$1" | wc -l | tr -d ' ')
  if [ "$left$files" = 00 ]; then said="$said${said:+, }$1"; else echo "$1: $left processes of its Chrome are left, and $files files or folders: $(cd "$d/$1" && find . -mindepth 1 -maxdepth 2 | sort | head -12 | tr '\n' ' ')"; wrong=1; fi; }
mkdir "$d/duration" "$d/head" "$d/term" "$d/hup" "$d/chrome" "$d/missing"
TMPDIR=$d/duration DURATION=1 node tools/run-chrome.mjs > "$d/duration.txt" 2>&1; code=$?
[ $code = 0 ] || { echo "duration: status $code, not 0"; wrong=1; }; check duration
TMPDIR=$d/head node tools/run-chrome.mjs 2> "$d/head.err" | head -3 > "$d/head.txt"; check head; grep '^run-chrome: ' "$d/head.err"
for way in term:TERM:143 hup:HUP:129; do IFS=: read -r w sig want <<< "$way"
  TMPDIR=$d/$w node tools/run-chrome.mjs > "$d/$w.txt" 2>&1 & pid=$!; lines "$d/$w.txt" $w; kill -$sig $pid; wait $pid 2>/dev/null; code=$?
  [ $code = $want ] || { echo "$w: status $code, not $want"; wrong=1; }; check $w; done
TMPDIR=$d/chrome DURATION=5 node tools/run-chrome.mjs > "$d/chrome.txt" 2>&1 & pid=$!; lines "$d/chrome.txt" chrome
main=$(ps -axww -o pid=,ppid=,command= | grep -F -- "--user-data-dir=$d/chrome/" | awk -v p=$pid '$2 == p { print $1 }'); [ -n "$main" ] && kill -9 $main
for i in $(seq 1 250); do kill -0 $pid 2>/dev/null || break; sleep 0.1; done; kill -9 $pid 2>/dev/null; wait $pid 2>/dev/null; code=$?
[ $code != 137 ] || { echo "chrome: run-chrome still waited 20 s after its DURATION"; wrong=1; }; check chrome
TMPDIR=$d/missing CHROME=$d/no-chrome node tools/run-chrome.mjs > "$d/missing.txt" 2>&1; code=$?
{ [ $code = 1 ] && [ "$(grep -c . "$d/missing.txt")" = 1 ]; } || { echo "missing: status $code, not 1, or more than a line: $(head -3 "$d/missing.txt" | tr '\n' ' ')"; wrong=1; }; check missing
kill -0 $other 2>/dev/null || { echo "another Chrome, not run-chrome's, was ended"; wrong=1; }
[ $wrong = 0 ] || exit 1
echo "no Chrome and no profile left after: $said; another Chrome lives on"
