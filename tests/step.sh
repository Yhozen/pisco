# SPDX-License-Identifier: GPL-2.0-or-later
# tests/step.sh: how tests/run.sh runs a step, and its parts (sourced there, and by tests/steps.sh, which checks it). In the folder of
# the repository, with out/ made; a step that fails sets fail=1.
#
# A script that broke must not pass. Its exit status does not always tell: in macOS's bash 3.2, `set -u`'s "unbound
# variable" ends a script with status 0 when it comes from an array's subscript or from arithmetic, or in a script with
# `set -e` and a trap on EXIT; and in every bash a script without `set -e` goes on after a command that is not there.
# So a step whose status is 0 fails all the same when its log has an error of the shell's own in one of our scripts, or
# has nothing in it.

# broke <log>: the first error of the shell's own ("tests/x.sh: line 12: ..."), if there is one. A job's end is
# not one ("line 12: 4711 Killed: 9 ...": a script that stops what it started)
broke() { grep -aE '(\.sh|^environment): line [0-9]+: ' "$1" | grep -avE ': line [0-9]+: +[0-9]+ ' | head -1; }

step() { # name, command...: one line, the log's tail on failure
  local name=$1 log=out/test-$1.log rc=0 why=; shift
  ( "$@" ) > "$log" 2>&1 || rc=$?   # (in a shell of its own: what ends a function of run.sh does not end run.sh)
  if [ $rc = 0 ]; then
    why=$(broke "$log")
    if [ -n "$why" ]; then why="its script broke, with exit status 0: $why"; elif ! grep -aq '[^ ]' "$log"; then why="exit status 0, but it said nothing"; fi
  fi
  if [ $rc = 0 ] && [ -z "$why" ]; then echo "ok    $name: $(grep -v '^ *$' "$log" | tail -${LINES_SHOWN:-1} | tr '\n' ';' | sed 's/;$//; s/;/; /g')"
  else echo "FAIL  $name (see $log)"; [ -z "$why" ] || echo "        $why"; tail -6 "$log" | sed 's/^/        /'; fail=1; fi
}

can() { # name, command...: whether the step can run here, by its own script's `can`; if not, why (one that gives no reason, or broke, fails)
  local name=$1 log=out/test-$1.can.log rc=0; shift
  ( "$@" can ) > "$log" 2>&1 || rc=$?
  if [ -n "$(broke "$log")" ] || grep -q '^Traceback ' "$log" || { [ $rc != 0 ] && ! grep -q '[^ ]' "$log"; }; then
    echo "FAIL  $name: whether it can run here is not known (exit status $rc, see $log)"; tail -3 "$log" | sed 's/^/        /'; fail=1; return 1
  fi
  [ $rc = 0 ] || { echo "skip  $name: $(cat "$log")"; return 1; }
}

part_of() { # n, steps, cuts: the n-th part of the steps; the second begins at the first cut, and so on. If there is none, or a cut is no step in its place, why
  local n=$1 cuts="$3 " at=1 s said=
  for s in $2; do
    if [ "$s" = "${cuts%% *}" ]; then at=$((at + 1)); cuts=${cuts#* }; fi
    [ "$at" != "$n" ] || said="$said $s"
  done
  [ -z "${cuts// /}" ] || { echo "it begins at ${cuts%% *}, which is no default step after the cut before it (tests/run.sh, cuts)"; return 1; }
  [ -n "$said" ] || { echo "there is no such part (tests/run.sh parts)"; return 1; }
  echo "${said# }"
}
