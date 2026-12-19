#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tools/perf/ab.sh <ref> [what...]: the speed of this checkout's lifted code against <ref>'s, by running the same
# programs built by each (docs/speed.md#the-speed-gate). tests/run.sh perf runs it.
#   <ref>     a commit, branch or tag; `baseline`: the commit in tools/perf/baseline (the nightly's). The base side
#             is <ref> checked out in a git worktree (PERF_BASE, default out/perf/base), with its own pisco, lifter and
#             build cache; the head side is this checkout as it is, uncommitted changes too.
#   what      perf32 bench nd tag (default: PERF_APPS, else all four; narbacular-drop is nd)
#     perf32  fixtures/perf32 (x87 workloads chosen from the games' profiles), built once here; lifted and compiled at
#             -O1 by each side's tools/build-app.sh, run in Node: each workload's ms, its checksum the same on both sides
#     bench   fixtures/bench (64-bit) the same way, at -O2: its five workloads
#     nd      Narbacular Drop: `pisco build recipes/narbacular-drop --yes` on each side (the installer fetched once into
#             ~/.pisco/inputs), then the menu-to-level session with SW_STRICT=1 SW_CLOCK=16667 SW_D3D9_STATS=1 under
#             tools/perf/frames.mjs: ms a frame from level-title to level (1,050 frames in the level) and from tutorial
#             to tutorial-4, as CPU time of all its threads (the wall time said beside it, not gated). Each side's checkpoint lines must be its recipes/narbacular-drop/traces/menu-to-level.txt
#     tag     Tag: The Power of Paint the same way (its build is about 11 minutes a side), the level2-paint session:
#             level2-gun to erase. Its lines are compared with recipes/tag/traces/level2-paint.txt where the side has it
#   A game whose installer cannot be fetched is skipped in one line.
# Each round runs base, head, then base again (PERF_PAIRS rounds, default 7); a workload's time is the least of its
# runs. The two base series give the noise: |base - base again| / base. A workload fails when head is slower than
# base by more than PERF_LIMIT percent (default 3; 5 when CI is set) or twice the noise, whichever is more.
# PERF_LIMITS gives a workload a floor of its own, as `<app>:<window>=<percent>` separated by spaces (default when CI
# is set: nd:tutorial=10, a window of 0.1 ms a frame that moved up to 5.3 % on GitHub's runners with the same code).
# Prints one line a workload; exit status 1 when one fails or a check does not hold, 2 when it cannot run.
# The machine should be quiet: the load average is printed before and after (docs/speed.md: a busy machine's times
# are wrong by half).
set -uo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd); cd "$root"
ref=${1:?usage: tools/perf/ab.sh <ref | baseline> [perf32 bench nd tag]}; shift
# (PERF_APPS, which .github/workflows/proofs.yml sets: the same, a recipe's name for a game)
what=$(echo ${*:-${PERF_APPS:-perf32 bench nd tag}} | sed 's/narbacular-drop/nd/g')
[ "$ref" = baseline ] && ref=$(sed -n 's/^\([0-9a-f]\{7,\}\).*/\1/p' tools/perf/baseline | head -1)
commit=$(git rev-parse --verify -q "$ref^{commit}") || { echo "ab: no commit $ref" >&2; exit 2; }
pairs=${PERF_PAIRS:-7}; limit=${PERF_LIMIT:-$([ -n "${CI:-}" ] && echo 5 || echo 3)}
limits=${PERF_LIMITS-$([ -n "${CI:-}" ] && echo nd:tutorial=10)}
O=$root/out/perf; base=${PERF_BASE:-$O/base}; mkdir -p "$O"; base=$(mkdir -p "$base" && cd "$base" && pwd)
exec > >(tee "$O/ab.log") 2>&1   # (the lines said, kept as out/perf/ab.log)
MINGW=${MINGW:-$HOME/tools/llvm-mingw-20261117-ucrt-ubuntu-22.04-x86_64}
load() { cut -d' ' -f1-3 /proc/loadavg 2> /dev/null || uptime | sed 's/.*load averages*: //'; }
echo "ab: base $ref ($(git log -1 --format='%h %s' "$commit" | cut -c1-70)), head $(git rev-parse --short HEAD)$(git diff --quiet HEAD -- . ':!out' || echo ' with changes'); $pairs rounds; load $(load)"

# ---- the two sides ----
if [ ! -e "$base/.git" ] || [ "$(git -C "$base" rev-parse HEAD 2> /dev/null)" != "$commit" ]; then
  git worktree remove --force "$base" > /dev/null 2>&1; rm -rf "$base"
  git worktree add --detach "$base" "$commit" > "$O/worktree.log" 2>&1 || { echo "ab: git worktree add failed ($O/worktree.log)" >&2; exit 2; }
fi
for t in "$root" "$base"; do
  (cd "$t" && cargo build -q --release -p pisco -p pisco-lifter) > "$O/cargo.log" 2>&1 || { echo "ab: cargo build failed in $t ($O/cargo.log)" >&2; exit 2; }
done
side() { [ "$1" = head ] && echo "$root" || echo "$base"; }
# each side's build output: here under out/perf/head, there under its own out/perf/base-side
dir() { [ "$1" = head ] && echo "$O/head" || echo "$base/out/perf-side"; }

# ---- the programs: build <name> on both sides; run <name> <side> <log>: lines "<workload> <value>" (ms; a game's
# ms a frame) on stdout, the run's checks in the log ----
fixture_exe() {
  case $1 in
    perf32) fixtures/perf32/build.sh "$O/perf32" > /dev/null 2> "$O/perf32.build.log" && echo "$O/perf32/perf32.exe" ;;
    bench) (cd fixtures/bench && cargo build -q --release) > "$O/bench.build.log" 2>&1 && echo "$root/fixtures/bench/target/x86_64-pc-windows-msvc/release/bench.exe" ;;
  esac
}
build_fixture() { # name side exe
  local d; d=$(dir "$2")/$1; mkdir -p "$d"
  (cd "$(side "$2")" && OPT=$([ "$1" = perf32 ] && echo -O1 || echo -O2) tools/build-app.sh "$3" "$d" > "$d.build.log" 2>&1) || { echo "ab: $1: the $2 side's build failed ($d.build.log)"; return 1; }
}
run_fixture() { # name side exe log
  local d; d=$(dir "$2")/$1
  (cd "$(side "$2")" && timeout 600 node web/run-node.mjs "$d/app.wasm" "$3") > "$4" 2>&1 || { echo "ab: $1 ($2) failed ($4)" >&2; return 1; }
  awk '{ for (i = 3; i < NF; i++) if ($i == "ms" && $(i + 1) == "checksum") print $1, $(i - 1) }' "$4"
}
game_recipe() { case $1 in nd) echo narbacular-drop ;; tag) echo tag ;; esac; }
game_session() { case $1 in nd) echo menu-to-level ;; tag) echo level2-paint ;; esac; }
game_trace() { case $1 in nd) echo recipes/narbacular-drop/traces/menu-to-level.txt ;; tag) echo recipes/tag/traces/level2-paint.txt ;; esac; }
# the windows measured: <name> <first checkpoint> <last checkpoint>
game_windows() { case $1 in nd) echo "level level-title level"; echo "tutorial tutorial tutorial-4" ;; tag) echo "gun level2-gun erase" ;; esac; }
build_game() { # game side
  local r; r=$(game_recipe "$1"); local d; d=$(dir "$2"); mkdir -p "$d"
  (cd "$(side "$2")" && timeout 3600 target/release/pisco build "recipes/$r" --yes --out "$d/img-$1" --cache "$d/cache") > "$d/$1.build.log" 2>&1 && return 0
  grep -q "input: .*fetch\|could not fetch\|download" "$d/$1.build.log" && ! ls "$HOME/.pisco/inputs/sha256/$(sed -n 's/^sha256 = "\(.*\)"/\1/p' "recipes/$r/recipe.toml" | head -1)" > /dev/null 2>&1 && { echo "skip  $1: its installer could not be fetched ($(grep -m1 -i 'fetch\|download' "$d/$1.build.log" | cut -c1-120))"; return 3; }
  echo "ab: $1: the $2 side's pisco build failed ($d/$1.build.log)"; return 1
}
run_game() { # game side log
  local t; t=$(side "$2")
  (cd "$t" && SW_STRICT=1 SW_CLOCK=16667 SW_D3D9_STATS=1 timeout 1800 node "$root/tools/perf/frames.mjs" "$3.run" -- target/release/pisco run "$(dir "$2")/img-$1" --session "recipes/$(game_recipe "$1")/sessions/$(game_session "$1").json") > "$3" 2>&1 || { echo "ab: $1 ($2): the session ended with exit code $? ($3, $3.run)" >&2; return 1; }
  game_windows "$1" | while read -r w a b; do
    awk -v w="$w" -v a="$a" -v b="$b" '$1 == "checkpoint" && $2 == a { f0 = $4 + 0; t0 = $(NF - 2); c0 = $NF } $1 == "checkpoint" && $2 == b { f1 = $4 + 0; t1 = $(NF - 2); c1 = $NF }
      END { if (f1 <= f0) exit; if (c1 == "-") printf "%s %.4f\n", w, (t1 - t0) / (f1 - f0)
            else printf "%s %.4f\n%s-wall %.4f\n", w, (c1 - c0) / (f1 - f0), w, (t1 - t0) / (f1 - f0) }' "$3"
  done
}
# the checks of one run: a fixture's checksums the same on both sides; a game's checkpoints its trace's
check() { # name side log
  case $1 in
    perf32|bench) grep -o '^[a-z0-9_-]* .*checksum [0-9a-f]*' "$3" | awk '{ print $1, $NF }' ;;
    nd|tag) local want; want=$(side "$2")/$(game_trace "$1")
      sed -n 's/^\(checkpoint .*\|session done: .*\) | wall .*/\1/p' "$3" > "$3.lines"
      if [ -f "$want" ]; then grep -v '^#' "$want" | diff - "$3.lines" > "$3.diff" && echo "trace as recorded" || echo "trace differs from $(game_trace "$1") (out/perf/$1/$2.*.log.diff)"
      else echo "time only (no $(game_trace "$1") on this side): $(md5sum < "$3.lines" | cut -c1-12)"; fi ;;
  esac
}

fail=0
for w in $what; do
  case $w in perf32|bench|nd|tag) ;; *) echo "ab: unknown: $w (perf32 bench nd tag)"; fail=1; continue ;; esac
  L=$O/$w; rm -rf "$L"; mkdir -p "$L"
  if [ $w = perf32 ] || [ $w = bench ]; then
    exe=$(fixture_exe $w) || { echo "ab: $w: the program did not build ($O/$w.build.log)"; fail=1; continue; }
    build_fixture $w base "$exe" && build_fixture $w head "$exe" || { fail=1; continue; }
    runner=run_fixture; arg=$exe
  else
    build_game $w base; rc=$?; [ $rc = 3 ] && continue; [ $rc = 0 ] || { fail=1; continue; }
    build_game $w head || { fail=1; continue; }
    runner=run_game; arg=
  fi
  # base, head, base again: each run's values in $L/<side>.<round>
  ok=1
  for i in $(seq 1 "$pairs"); do
    for s in base head again; do
      sd=$s; [ $s = again ] && sd=base
      if [ $runner = run_fixture ]; then run_fixture $w $sd "$arg" "$L/$s.$i.log" > "$L/$s.$i.t" || { ok=0; break 2; }
      else run_game $w $sd "$L/$s.$i.log" > "$L/$s.$i.t" || { ok=0; break 2; }; fi
      check $w $sd "$L/$s.$i.log" > "$L/$s.$i.check"
    done
  done
  # (each side's first run beside the summary, out/perf/*.log: what .github/workflows/proofs.yml keeps)
  for s in base head; do for f in "$L/$s.1.log" "$L/$s.1.log.run"; do [ -f "$f" ] && cp "$f" "$O/$w.$s${f##*.1.log}.log"; done; done
  for f in "$L"/*.t; do sed "s|^|${f##*/} |" "$f"; done > "$O/$w.times.log"   # (every run's numbers)
  [ $ok = 1 ] || { fail=1; continue; }
  # the checks: a side's runs all print (a fixture) or reach (a game) the same; a fixture's checksums the same on both
  # sides; a game's checkpoints its trace's
  for s in base head; do
    files=$(ls "$L"/$s.*.check; [ $s = head ] || ls "$L"/again.*.check)
    [ "$(cat $files /dev/null | md5sum | cut -c1-32)" = "$(for f in $files; do cat "$L/$s.1.check"; done | md5sum | cut -c1-32)" ] || { echo "FAIL  $w: the $s side's runs differ in what they print or reach ($L/*.check)"; fail=1; }
    grep -h differs "$L/$s.1.check" | sed "s/^/FAIL  $w ($s): /" | grep . && fail=1
    # (and how, in the log itself: a CI log is read where its artifacts may not be; < the trace, > this run)
    if grep -q differs "$L/$s.1.check" && [ -s "$L/$s.1.log.diff" ]; then
      sed -n 1,40p "$L/$s.1.log.diff" | sed "s/^/      /"
      echo "      (what else the run said, first 25 lines)"; grep -vE '^(checkpoint |session done: )' "$L/$s.1.log" | sed -n 1,25p | cut -c1-200 | sed "s/^/      /"
    fi
  done
  if [ $runner = run_fixture ] && ! cmp -s "$L/base.1.check" "$L/head.1.check"; then echo "FAIL  $w: head's checksums are not base's (< base, > head):"; diff "$L/base.1.check" "$L/head.1.check" | head -6; fail=1; fi
  # the times: min of each series
  awk -v w="$w" -v limit="$limit" -v limits="$limits" -v note="$([ $runner = run_game ] && sed 's/: [0-9a-f]*$//' "$L/head.1.check")" '
    { split(FILENAME, p, "/"); split(p[length(p)], q, "."); s = q[1]; k = $1; v = $2 + 0
      if (!((s, k) in m) || v < m[s, k]) m[s, k] = v; keys[k] = 1; if (!(k in order)) order[k] = ++n }
    END {
      bad = 0; nl = split(limits, ls, / +/)
      for (i = 1; i <= nl; i++) if (split(ls[i], kv, "=") == 2) own[kv[1]] = kv[2] + 0
      for (k in keys) list[order[k]] = k
      for (i = 1; i <= n; i++) { k = list[i]; b = m["base", k]; h = m["head", k]; a = m["again", k]
        if (!(b > 0) || !(h > 0)) { printf "FAIL  %s %-12s no time measured (base %s, head %s)\n", w, k, b, h; bad = 1; continue }
        d = 100 * (h - b) / b; noise = 100 * (a > b ? a - b : b - a) / b
        floor = (w ":" k) in own ? own[w ":" k] : limit; lim = floor > 2 * noise ? floor : 2 * noise
        game = w == "nd" || w == "tag"; f = game ? "%9.3f" : "%9d"; unit = game ? "ms a frame" : "ms"
        info = k ~ /-wall$/   # (a game is gated on its CPU time a frame; the wall time is said: another job on the machine moves it)
        printf "%s  %s %-12s base " f "  head " f " %s (%+.1f%%); base again %+.1f%%; %s%s\n", (info ? "     " : d > lim ? "FAIL" : "ok  "), w, k, b, h, unit, d, (a - b) * 100 / b, (info ? "not gated" : sprintf("limit %.1f%%", lim)), (note != "" && !info ? "; " note : "")
        if (d > lim && !info) bad = 1 }
      exit bad }' "$L"/*.t || fail=1
done
echo "ab: load $(load)"
exit $fail
