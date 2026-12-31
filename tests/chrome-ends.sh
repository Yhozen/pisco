#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/run.sh chromeends: tools/run-chrome.mjs leaves no Chrome and no temporary profile behind, however it ends. A page
# that prints a line every 20 ms (a data: address, so nothing is built and no server runs) is ended in nine ways,
# one run has no Chrome to start, and two run side by side. And each run shows its own page, whatever ports others have:
#   duration  by itself, after DURATION
#   head      its output is closed after three lines (`| head -3`): a line written after that is an error, EPIPE
#   limit     by its time limit, TIMEOUT: status 124
#   term, hup, int  by SIGTERM, by SIGHUP (a closed terminal) and by SIGINT (Ctrl-C)
#   early     by SIGTERM as soon as its profile's folder is there, five times
#   late      by itself, with a helper beside Chrome that makes the profile's folder again and again for 5 s: what a helper
#             of Chrome's own did now and then, when it was still starting as the browser ended
#   chrome    its Chrome is ended first, by a signal: said, status 133, without waiting for the time limit
#   missing   CHROME names no program: said in a line, status 1
#   beside    each has its Chrome's processes in a group of its own; one is ended by SIGTERM, the other's browser lives
#             and its page prints on, until it is ended too
#   same      two at once with one PORT, which was their Chrome's too (plus 1000): each prints its own page's lines alone
#   kept      two at once on one kept profile, which one Chrome alone can have: neither prints the other's lines, and one
#             of them ends by itself, status 133
#   taken     PORT is another program's: said, status 1, without waiting for the time limit; that program gets no request
# Each run has a TMPDIR of its own (but for `kept`: the two share one, not looked into, as Chrome leaves folders there with
# a kept profile): after it no process may have that folder in its command line, and the folder must be
# empty (hidden files and the folders Chrome makes there itself on Linux count too). Another Chrome, started here with a
# profile outside that folder, must be alive at the end: run-chrome ends its own only. Skipped without Chrome. Environment: CHROME.
set -uo pipefail
root=$(cd "$(dirname "$0")/.." && pwd); cd "$root"
chrome=${CHROME:-}; [ -n "$chrome" ] || { [ "$(uname)" = Darwin ] && chrome="/Applications/Google Chrome.app/Contents/MacOS/Google Chrome" || chrome=google-chrome; }
if [ ! -x "$chrome" ] && ! command -v "$chrome" > /dev/null; then echo "skipped: no $chrome"; exit 0; fi
export CHROME="$chrome" TIMEOUT=60 URL='data:text/html,<script>let n = 0; setInterval(() => console.log("line " + ++n), 20)</script>'
d=$(mktemp -d "${TMPDIR:-/tmp}/ce.XXXXXX"); d=$(cd "$d" && pwd -P); other=
of() { ps -axww -o pid=,command= | grep -F -- "--user-data-dir=$1" | grep -v -e grep -e run-chrome | awk '{ print $1 }'; }   # the processes of a profile under $1
clean() { for p in $(of "$d/"); do kill -9 $p 2>/dev/null; done; wait 2>/dev/null; rm -rf "$d"; }; trap clean EXIT
wrong=0; said=
mkdir "$d/other"; "$chrome" --headless=new --no-sandbox --no-first-run --user-data-dir="$d/other" about:blank > /dev/null 2>&1 & other=$!
lines() { for i in $(seq 1 300); do [ "$(grep -s '^line ' "$1" | wc -l)" -ge 3 ] && return; sleep 0.1; done; echo "$2: the page printed nothing in 30 s"; wrong=1; }
check() { # check <way>: what is left a moment after run-chrome has ended (Chrome's helpers end just after it)
  local left files; for i in 1 2 3 4 5 6 7 8 9 10; do left=$(of "$d/$1/" | wc -l | tr -d ' '); [ "$left" = 0 ] && break; sleep 0.2; done
  files=$(ls -A "$d/$1" | wc -l | tr -d ' ')
  if [ "$left$files" = 00 ]; then said="$said${said:+, }$1"; else echo "$1: $left processes of its Chrome are left, and $files files or folders: $(cd "$d/$1" && find . -mindepth 1 -maxdepth 2 | sort | head -12 | tr '\n' ' ')"; wrong=1; fi; }
mkdir "$d/duration" "$d/head" "$d/term" "$d/hup" "$d/chrome" "$d/missing" "$d/limit" "$d/int" "$d/beside" "$d/stays" "$d/early" "$d/late"
TMPDIR=$d/duration DURATION=1 node tools/run-chrome.mjs > "$d/duration.txt" 2>&1; code=$?
[ $code = 0 ] || { echo "duration: status $code, not 0"; wrong=1; }; check duration
TMPDIR=$d/head node tools/run-chrome.mjs 2> "$d/head.err" | head -3 > "$d/head.txt"; check head; grep '^run-chrome: ' "$d/head.err"
within() { local i; for i in $(seq 1 300); do kill -0 $1 2>/dev/null || break; sleep 0.1; done; [ $i -lt 300 ] || { echo "$2: still there after 30 s"; wrong=1; kill -TERM $1; }; wait $1 2>/dev/null; }   # the status of run-chrome <pid>, which ends by itself
TMPDIR=$d/limit TIMEOUT=2 node tools/run-chrome.mjs > "$d/limit.txt" 2>&1 & within $! limit; code=$?
[ $code = 124 ] || { echo "limit: status $code, not 124"; wrong=1; }; check limit
for way in term:TERM:143 hup:HUP:129 int:INT:130; do IFS=: read -r w sig want <<< "$way"
  TMPDIR=$d/$w node tools/run-chrome.mjs > "$d/$w.txt" 2>&1 & pid=$!; lines "$d/$w.txt" $w; kill -$sig $pid; wait $pid 2>/dev/null; code=$?
  [ $code = $want ] || { echo "$w: status $code, not $want"; wrong=1; }; check $w; done
for i in 1 2 3 4 5; do TMPDIR=$d/early node tools/run-chrome.mjs > "$d/early.txt" 2>&1 & pid=$!
  for n in $(seq 1 2000); do [ -z "$(ls -A "$d/early")" ] || break; done; kill -TERM $pid; wait $pid 2>/dev/null; code=$?
  [ $code = 143 ] || { echo "early: status $code, not 143"; wrong=1; }; done; check early
cat > "$d/with-helper" <<'W'
#!/bin/bash
for a in "$@"; do case $a in --user-data-dir=*) profile=${a#*=} ;; esac; done
(for i in $(seq 1 250); do mkdir -p "$profile/Default"; sleep 0.02; done) > /dev/null 2>&1 &
exec "$REAL_CHROME" "$@"
W
chmod +x "$d/with-helper"
TMPDIR=$d/late REAL_CHROME=$chrome CHROME=$d/with-helper DURATION=1 node tools/run-chrome.mjs > "$d/late.txt" 2>&1; code=$?
[ $code = 0 ] || { echo "late: status $code, not 0"; wrong=1; }; check late
browser() { ps -axww -o pid= -o ppid= -o command= | grep -F -- "--user-data-dir=$d/$1/" | awk -v p=$2 '$2 == p { print $1 }'; }   # the Chrome that run-chrome <pid> started
TMPDIR=$d/chrome node tools/run-chrome.mjs > "$d/chrome.txt" 2>&1 & pid=$!; lines "$d/chrome.txt" chrome
main=$(browser chrome $pid); [ -n "$main" ] && kill -9 $main; within $pid chrome; code=$?
{ [ $code = 133 ] && grep -q '^Chrome ended by itself (SIGKILL)' "$d/chrome.txt"; } || { echo "chrome: status $code, 133 expected, and the line that says so: $(tail -1 "$d/chrome.txt")"; wrong=1; }; check chrome
TMPDIR=$d/missing CHROME=$d/no-chrome node tools/run-chrome.mjs > "$d/missing.txt" 2>&1; code=$?
{ [ $code = 1 ] && [ "$(grep -c . "$d/missing.txt")" = 1 ]; } || { echo "missing: status $code, not 1, or more than a line: $(head -3 "$d/missing.txt" | tr '\n' ' ')"; wrong=1; }; check missing
# two at once
TMPDIR=$d/stays node tools/run-chrome.mjs > "$d/stays.txt" 2>&1 & stays=$!; TMPDIR=$d/beside node tools/run-chrome.mjs > "$d/beside.txt" 2>&1 & pid=$!
lines "$d/stays.txt" stays; lines "$d/beside.txt" beside
main=$(browser stays $stays); for w in stays:$main beside:$(browser beside $pid); do
  groups=$(ps -axww -o pgid= -o command= | grep -F -- "--user-data-dir=$d/${w%:*}/" | grep -v -e grep -e run-chrome | awk '{ print $1 }' | sort -u | tr '\n' ' ')
  [ "$groups" = "${w#*:} " ] || { echo "beside: the Chrome of ${w%:*} is ${w#*:}, and its processes are in the groups $groups"; wrong=1; }; done
kill -TERM $pid; wait $pid 2>/dev/null; check beside; n=$(grep -c '^line ' "$d/stays.txt")
for i in $(seq 1 100); do [ "$(grep -c '^line ' "$d/stays.txt")" -gt $((n + 5)) ] && break; sleep 0.1; done
{ [ -n "$main" ] && kill -0 $main 2>/dev/null && [ "$i" -lt 100 ]; } || { echo "beside: the other run's Chrome ended too, or its page stopped at line $n"; wrong=1; }
kill -TERM $stays; wait $stays 2>/dev/null; check stays
# each run's own page: these print a word of theirs
page() { echo "data:text/html,<script>setInterval(() => console.log(\"line $1\"), 20)</script>"; }
own() { [ "$(grep '^line ' "$d/$1.txt" | sort -u)" = "line $1" ] || { echo "$1: not its own page's lines alone: $(grep '^line ' "$d/$1.txt" | sort | uniq -c | tr -s ' ' | tr '\n' ';')"; wrong=1; }; }
mkdir "$d/one" "$d/two" "$d/kept" "$d/taken"; port=$((8000 + RANDOM % 1000))
TMPDIR=$d/one PORT=$port URL=$(page one) node tools/run-chrome.mjs > "$d/one.txt" 2>&1 & one=$!
TMPDIR=$d/two PORT=$port URL=$(page two) node tools/run-chrome.mjs > "$d/two.txt" 2>&1 & two=$!
lines "$d/one.txt" one; lines "$d/two.txt" two
for w in one:$one two:$two; do kill -TERM ${w#*:}; wait ${w#*:} 2>/dev/null; own ${w%:*}; check ${w%:*}; done
for wait in 0.2 0.3; do rm -rf "$d/profile"
  TMPDIR=$d/kept CHROME_PROFILE=$d/profile URL=$(page kept1) node tools/run-chrome.mjs > "$d/kept1.txt" 2>&1 & one=$!; sleep $wait
  TMPDIR=$d/kept CHROME_PROFILE=$d/profile URL=$(page kept2) node tools/run-chrome.mjs > "$d/kept2.txt" 2>&1 & two=$!
  for i in $(seq 1 300); do kill -0 $one 2>/dev/null && kill -0 $two 2>/dev/null || break; sleep 0.1; done
  if kill -0 $one 2>/dev/null; then stays=1 pid=$one ends=$two; else stays=2 pid=$two ends=$one; fi; within $ends "kept, $wait s apart"; code=$?
  lines "$d/kept$stays.txt" "kept, $wait s apart"; kill -TERM $pid; wait $pid 2>/dev/null; own kept$stays
  { [ $code = 133 ] && ! grep -q '^line ' "$d/kept$((3 - stays)).txt"; } || { echo "kept, $wait s apart: the run without the profile ended with $code, not 133, or printed a page's lines: $(tail -2 "$d/kept$((3 - stays)).txt" | tr '\n' ';')"; wrong=1; }
done
node -e 'let n = 0; const s = require("http").createServer((q, r) => { console.log(q.url); r.end(); }); s.listen(0, "127.0.0.1", () => console.log(s.address().port))' > "$d/server.txt" & server=$!
for i in $(seq 1 100); do [ -s "$d/server.txt" ] && break; sleep 0.1; done
TMPDIR=$d/taken PORT=$(head -1 "$d/server.txt") TIMEOUT=20 URL= node tools/run-chrome.mjs "$d/none.wasm" "$d/none.exe" > "$d/taken.txt" 2>&1; code=$?; kill $server; wait $server 2>/dev/null
{ [ $code = 1 ] && grep -q "^run-chrome: .*port $(head -1 "$d/server.txt")" "$d/taken.txt" && [ "$(wc -l < "$d/server.txt")" = 1 ]; } || { echo "taken: status $code, not 1, or not said, or the other program was asked: $(head -3 "$d/taken.txt" | cut -c1-200 | tr '\n' ' '); $(sed 1d "$d/server.txt" | head -3 | tr '\n' ' ')"; wrong=1; }; check taken
kill -0 $other 2>/dev/null || { echo "another Chrome, not run-chrome's, was ended"; wrong=1; }
[ $wrong = 0 ] || exit 1
echo "no Chrome and no profile left after: $said; another Chrome lives on; each run shows its own page"
