#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/steps.sh: tests/step.sh, which runs every step of tests/run.sh: a script that breaks in one of the ways below
# must fail its step, whatever its exit status, and one that does its work must pass. The scripts are written into
# out/steps and run by this machine's bash (3.2 on macOS, 5 on Linux).
set -uo pipefail
root=$(cd "$(dirname "$0")/.." && pwd)
d=$root/out/steps; rm -rf "$d"; mkdir -p "$d/out"; cd "$d"
. "$root/tests/step.sh"
bad=0; n=0; zero=0
# <what is expected: ok, FAIL or skip> <step or can> <name> <lines of the script>
try() {
  local want=$1 how=$2 name=$3 got; shift 3
  { echo '#!/bin/bash'; printf '%s\n' "$@"; } > "$name.sh"; chmod +x "$name.sh"
  [ "$want" != FAIL ] || { ./"$name.sh" > /dev/null 2>&1 && zero=$((zero + 1)); }
  fail=0; $how "$name" ./"$name.sh" > said.txt; got=$(head -1 said.txt | cut -d' ' -f1); n=$((n + 1))
  if [ "$got" != "$want" ] || [ $fail != $([ "$want" = FAIL ] && echo 1 || echo 0) ]; then bad=$((bad + 1)); echo "$name: $got (fail=$fail), not $want:"; cat said.txt; fi
}
try ok   step works      'set -uo pipefail' 'echo done'
try ok   step stops-job  'sleep 30 & p=$!' 'kill -9 $p; wait $p' 'echo done'
try FAIL step fails      'echo no; exit 1'
try FAIL step subscript  'set -uo pipefail' 'a[nope]=1' 'echo done'
try FAIL step arithmetic 'set -uo pipefail' 'echo $((nope + 1))' 'echo done'
try FAIL step names      'set -uo pipefail' 'f() { echo "$nope"; }' 'x=$(f)' 'echo done'
try FAIL step with-trap  'set -euo pipefail' 'trap "true" EXIT' 'echo "$nope"' 'echo done'
try FAIL step no-command 'set -uo pipefail' 'no_such_command_here' 'echo PASS'
try FAIL step silent     'exit 0'
try ok   step maps       'set -uo pipefail' 'k=(); printf "%s\n" one ${k[@]+"${k[@]}"}'
try skip can  cannot     'echo "no such thing here"; exit 1'
try FAIL can  mute       'exit 1'
try FAIL can  cannot-say 'set -uo pipefail' 'echo "$nope"'
# a function of run.sh's own that breaks ends itself, not the run
f() { echo $((nope + 1)); echo done; }
fail=0; step function f > said.txt; n=$((n + 1)); grep -q '^FAIL  function' said.txt && [ $fail = 1 ] || { bad=$((bad + 1)); echo "function:"; cat said.txt; }
# (a step that can run says nothing, and the step follows)
printf '#!/bin/bash\nexit 0\n' > able.sh; chmod +x able.sh; n=$((n + 1)); fail=0; [ -z "$(can able ./able.sh)" ] && can able ./able.sh || { bad=$((bad + 1)); echo "able: not able"; }
# the parts of the default steps: cut in order; a cut that is no step, or not in its place, and a part that is not there are refused
part() { local want=$1 got; shift; got=$(part_of "$@") || got=no; n=$((n + 1)); [ "$got" = "$want" ] || { bad=$((bad + 1)); echo "part $*: $got, not $want"; }; }
part "a b" 1 "a b c d" "c"; part "c d" 2 "a b c d" "c"; part "a b" 1 "a b" ""; part "c new d" 2 "a b c new d" "c"
part no 1 "a b c" "x"; part no 1 "a b c" "c b"; part no 1 "a b" "a"; part no 3 "a b c" "c"; part no "" "a b" "b"
# together they are the default steps, in order, each once; and parts.yml has one job for each
default=$(sed -n 's/^default="\(.*\)"$/\1/p' "$root/tests/run.sh"); parts=$("$root/tests/run.sh" parts); n=$((n + 1))
[ -n "$default" ] && [ "$(echo $(cut -d' ' -f2- <<<"$parts"))" = "$(echo $default)" ] || { bad=$((bad + 1)); echo "the parts are not the default steps:"; echo "$parts"; }
twice=$(tr ' ' '\n' <<<"$default" | sort | uniq -d); n=$((n + 1)); [ -z "$twice" ] || { bad=$((bad + 1)); echo "twice in default:" $twice; }
jobs=$(sed -n "s/^ *part: \(\[[0-9, ]*\]\)$/\1/p" "$root/.github/workflows/parts.yml"); want="[$(cut -d' ' -f1 <<<"$parts" | tr '\n' ',' | sed 's/,$//; s/,/, /g')]"; n=$((n + 1))
[ "$jobs" = "$want" ] || { bad=$((bad + 1)); echo "parts.yml runs the parts $jobs, not $want"; }
# (each job its own part, and none taken from the list again)
yml=$(grep -v '^ *#' "$root/.github/workflows/parts.yml"); n=$((n + 1))
grep -qxF '          tests/run.sh part ${{ matrix.part }} | tee out/steps.txt' <<<"$yml" && ! grep -qE '(exclude|include):' <<<"$yml" || { bad=$((bad + 1)); echo "parts.yml: a job does not run its own part, or the parts have an exclude or include"; }
echo "$((n - bad)) of $n cases as they must be (bash ${BASH_VERSION%%(*}: $zero of the scripts that break end with status 0)"
[ $bad = 0 ]
