#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tools/aotjit/live.sh [runs [tierat]]: tiering up from the JIT to pisco while the program runs, on fixtures/a64bench
# in Node. Each workload starts in the JIT alone (tools/aotjit/a2w.py LIVE=1), which profiles itself as it runs: no
# Unicorn, no profile file. After run `tierat` (default 1) live.mjs lifts the chunks that turned out hot, with the
# call targets the JIT saw, and loads them into the same process; the runs after it are lifted where it counts.
# Prints each run's ms (default 6 runs) and the tier-up's cost; fails when a checksum changes. KS picks the workloads
# (default all but float, whose NEON arithmetic is not a2w.py's); FIXTURE=a64mega runs fixtures/a64mega's (sends and
# virtual calls with 4 and 64 targets a site), FIXTURE=a64interp a bytecode interpreter's and FIXTURE=big
# tools/aotjit/bigprog.py's program (BIG functions, default 2,000: a framework's worth of code) with its wide frame
# (KS=2: every function a few times, none ten thousand), FIXTURE=sites tools/aotjit/sitesprog.py's (CLASSES classes,
# default 512, each sent to from a call site of its own, all through one objc_msgSend); NTARGETS is the targets the JIT keeps a site (default 64).
# FRAMES=1 runs a64mega's frame-sized workloads 300 times (the runs and tierat default to 300 and 10), lifting
# in the background while they go on (live.mjs ASYNC), and prints the medians: a UI's frames before and after.
# OUT keeps the files. Needs clang with its AArch64
# and wasm32 targets, ld.lld, wasm-ld, Node 22 or later (NODE), the built lifter (LIFTER) and python3 with capstone
set -euo pipefail
R=$(cd "$(dirname "$0")/../.." && pwd); T=$R/tools/aotjit; F=$R/fixtures/a64bench
L=${LIFTER:-$R/target/release/lifter}; export LIFTER=$L
o=${OUT:-$(mktemp -d)}; mkdir -p "$o"; cd "$o"; [ -n "${OUT:-}" ] || trap 'rm -rf "$o"' EXIT
A="-target aarch64-linux-gnu -O2 -ffreestanding -fno-builtin -fno-stack-protector -fno-pic -mno-outline-atomics -march=armv8-a"
[ -n "${FRAMES:-}" ] && { FIXTURE=a64mega; KS=${KS:-4 5 6 7}; export ASYNC=1 QUIET=1; set -- "${1:-300}" "${2:-10}"; }
case ${FIXTURE:-a64bench} in
  a64bench) src=$F/bench.c; names=(fib fnv sort float gather objc virt); ks=${KS:-0 1 2 4 5 6} ;;
  a64mega) src=$R/fixtures/a64mega/mega.c; names=(sends-4 sends-64 virtual-4 virtual-64 frame-sends-4 frame-sends-64 frame-virtual-4 frame-virtual-64)
    ks=${KS:-0 1 2 3} ;;
  a64interp) src=$R/fixtures/a64interp/interp.c; names=(interp frame-interp); ks=${KS:-0 1} ;;
  big) python3 "$T/bigprog.py" "${BIG:-2000}" wide > big.c; src=big.c; names=(frame work wide-frame); ks=${KS:-0} ;;
  sites) python3 "$T/sitesprog.py" "${CLASSES:-512}" > sites.c; src=sites.c; names=(sites frame-sites); ks=${KS:-1} ;;
  *) echo "live.sh: FIXTURE is a64bench, a64mega, a64interp, big or sites" >&2; exit 2 ;;
esac
clang $A -c "$src" -o bench.o; clang $A -c "$F/msgsend.S" -o msgsend.o; ld.lld -static -e _start -o bench.a64 bench.o msgsend.o
# pisco's chunks: a hot function tiers up with the whole chunk it is in
rm -rf full; mkdir full; "$L" bench.a64 full/bench.c > /dev/null 2>&1; grep -ho '^u64 c_[0-9a-f]*' full/bench*.c | sed 's/u64 c_//' | sort > chunks.txt
LIVE=1 python3 "$T/a2w.py" bench.a64 jit.wasm 2> /dev/null
for k in $ks; do
  echo "${names[$k]}:"; "${NODE:-node}" "$T/live.mjs" bench.a64 jit.wasm chunks.txt "$k" "${1:-6}" "${2:-1}" | sed 's/^/  /'
done
