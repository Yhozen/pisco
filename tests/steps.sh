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
echo "$((n - bad)) of $n cases as they must be (bash ${BASH_VERSION%%(*}: $zero of the scripts that break end with status 0)"
[ $bad = 0 ]
