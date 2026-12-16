#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/a64live/run.sh: tools/aotjit/live.sh tiers fixtures/a64bench up from a2w.py's JIT to pisco's lifted code while
# it runs, in one wasm process: the JIT's own profile finds hot chunks, the lifted module loads into the running
# process, and the runs after the tier-up give the same checksums with the tiered functions entered at most a tenth
# as often from the JIT (live.mjs fails otherwise). Three runs of the workloads that cross (fib, objc, virt), then
# fixtures/a64mega's call site with 64 targets: the JIT's profile must have kept most of them
set -euo pipefail
R=$(cd "$(dirname "$0")/../.." && pwd); o=$(mktemp -d); trap 'rm -rf "$o"' EXIT
KS="0 5 6" OUT="$o/b" "$R/tools/aotjit/live.sh" 3 1 > "$o/out" || { cat "$o/out"; echo "a64live: the tier-up failed"; exit 1; }
[ "$(grep -c '^  tier-up:' "$o/out")" = 3 ] || { cat "$o/out"; echo "a64live: a workload did not tier up"; exit 1; }
FIXTURE=a64mega KS=3 OUT="$o/m" "$R/tools/aotjit/live.sh" 3 1 > "$o/mega" || { cat "$o/mega"; echo "a64live: a64mega's tier-up failed"; exit 1; }
t=$(sed -n 's/^  tier-up: .* chunks, \([0-9]*\) call targets.*/\1/p' "$o/mega")
[ "${t:-0}" -ge 40 ] || { cat "$o/mega"; echo "a64live: the JIT kept ${t:-no} call targets for a64mega's 64"; exit 1; }
echo "fib, objc and virt tier up from a2w.py's JIT to pisco's lifted code while they run, in one wasm process: same checksums; a64mega's site with 64 targets: $t kept"
