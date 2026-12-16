#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/a64live/run.sh: tools/aotjit/live.sh tiers fixtures/a64bench up from a2w.py's JIT to pisco's lifted code while
# it runs, in one wasm process: the JIT's own profile finds hot chunks, the lifted module loads into the running
# process, and the runs after the tier-up give the same checksums with the tiered functions entered at most a tenth
# as often from the JIT (live.mjs fails otherwise). Three runs of the workloads that cross (fib, objc, virt)
set -euo pipefail
R=$(cd "$(dirname "$0")/../.." && pwd); o=$(mktemp -d); trap 'rm -rf "$o"' EXIT
KS="0 5 6" OUT="$o" "$R/tools/aotjit/live.sh" 3 1 > "$o/out" || { cat "$o/out"; echo "a64live: the tier-up failed"; exit 1; }
[ "$(grep -c '^  tier-up:' "$o/out")" = 3 ] || { cat "$o/out"; echo "a64live: a workload did not tier up"; exit 1; }
echo "fib, objc and virt tier up from a2w.py's JIT to pisco's lifted code while they run, in one wasm process: same checksums"
