#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tools/aotjit/run.sh [workload...]: the AOT plus JIT mix on fixtures/a64bench, natively. A JIT (Unicorn: QEMU's
# TCG) runs the program and profiles it: which functions it spends its instructions in, and where each blr and br
# goes. pisco then lifts only the hot functions (LIFTER_A64_JIT=1 LIFTER_A64_ONLY: the rest stays the JIT's) with
# the call targets seen (LIFTER_A64_TARGETS), and the mix runs: the JIT until it reaches a lifted function, the lifted
# code until that returns. Prints each workload's ms: the host's own build, the JIT alone, the mix, everything
# lifted, everything lifted with the targets (the least of ROUNDS runs, default 3); fails when a checksum is not the host's. OUT keeps the files; HOT is
# the share of a workload's instructions its hot functions cover (default 95). Needs clang with its AArch64 target,
# ld.lld, the built lifter (LIFTER) and Unicorn 2.1.4's C library (UNICORN_LIB: its directory; by default the one
# in the unicorn Python package, pip install unicorn==2.1.4)
set -euo pipefail
R=$(cd "$(dirname "$0")/../.." && pwd); F=$R/fixtures/a64bench; T=$R/tools/aotjit
L=${LIFTER:-$R/target/release/lifter}; ks=${*:-0 1 2 3 4 5 6}
U=${UNICORN_LIB:-$(python3 -c 'import os, unicorn; print(os.path.join(os.path.dirname(unicorn.__file__), "lib"))')}
o=${OUT:-$(mktemp -d)}; mkdir -p "$o"; cd "$o"
A="-target aarch64-linux-gnu -O2 -ffreestanding -fno-builtin -fno-stack-protector -fno-pic -mno-outline-atomics -march=armv8-a"
clang $A -c "$F/bench.c" -o bench.o; clang $A -c "$F/msgsend.S" -o msgsend.o; ld.lld -static -e _start -o bench.a64 bench.o msgsend.o
clang -O2 -o host "$F/host.c" "$F/bench.c"
lift() { rm -rf "$1"; mkdir "$1"; env "${@:2}" "$L" bench.a64 "$1/bench.c" > /dev/null 2>&1; }
native() { clang -O2 -I"$R/rt" -I"$1" -w -o "$2" "${@:3}" "$1"/bench*.c -lm; }
# best <command>: run it ROUNDS times (default 3); each workload's line with its least ms
best() { for r in $(seq ${ROUNDS:-3}); do "$@"; done | awk '{ if (!($1 in m) || $3 < m[$1]) { m[$1] = $3; l[$1] = $0 } } END { for (k in l) print l[k] }' | sort -n; }
jitbin() { native "$1" "$2" "$T/jit.c" "$U/libunicorn.so.2" -Wl,-rpath,"$U"; }
lift full; native full lifted "$R/tools/perf/a64/aotrt.c"
grep -ho '^u64 c_[0-9a-f]*' full/bench*.c | sed 's/u64 c_//' | sort > starts.txt
lift seam LIFTER_A64_JIT=1; jitbin seam jit
best ./jit jit $ks > jit.txt; ./jit profile starts.txt $ks > /dev/null 2> prof.txt
./jit targets $ks > /dev/null 2> targets.raw; sed -n 's/^to //p' targets.raw > targets.txt
# the hot functions: in each workload, the fewest that cover HOT % of its instructions, and every function entered
# 10,000 times or more (each time the mix crosses from the JIT to lifted code or back costs about as much as a
# hundred instructions in the JIT)
awk -v hot="${HOT:-95}" 'function flush() { for (i = 1; i <= n; i++) for (j = i + 1; j <= n; j++) if (p[j] > p[i]) { t = p[i]; p[i] = p[j]; p[j] = t; t = a[i]; a[i] = a[j]; a[j] = t }
  s = 0; for (i = 1; i <= n && s < hot; i++) { print a[i]; s += p[i] } n = 0 }
  /^fn / { if ($2 != w) flush(); w = $2; n++; a[n] = $3; p[n] = $5; if ($6 >= 10000) print $3 } END { flush() }' prof.txt | sort -u > hot.txt
lift mix LIFTER_A64_JIT=1 LIFTER_A64_ONLY=hot.txt LIFTER_A64_TARGETS=targets.txt; jitbin mix mixjit
grep -ho 'case 0x[0-9a-f]*' mix/bench_*.c | sed 's/case 0x//' | sort -u > entries.txt
best ./mixjit hybrid entries.txt $ks > mix.txt
lift tgt LIFTER_A64_TARGETS=targets.txt; native tgt lifted-targets "$R/tools/perf/a64/aotrt.c"
best ./host $ks > host.txt; best ./lifted $ks > lifted.txt; best ./lifted-targets $ks > targets-run.txt
echo "hot functions: $(wc -l < hot.txt) of $(wc -l < starts.txt); call and jump sites with targets: $(wc -l < targets.txt)"
printf '%-8s %10s %10s %10s %10s %14s\n' ms host JIT mix lifted "lifted+targets"
rc=0
for k in $ks; do
  row() { awk -v k=$k '$1 == k { print $2, $3 }' "$1"; }
  read hs ht <<< "$(row host.txt)"; read js jt <<< "$(row jit.txt)"; read ms mt <<< "$(row mix.txt)"
  read ls lt <<< "$(row lifted.txt)"; read ts tt <<< "$(row targets-run.txt)"
  n=$(echo fib fnv sort float gather objc virt | cut -d' ' -f$((k + 1)))
  printf '%-8s %10s %10s %10s %10s %14s\n' "$n" "$ht" "$jt" "$mt" "$lt" "$tt"
  for s in "$js" "$ms" "$ls" "$ts"; do [ "$s" = "$hs" ] || { echo "  $n: checksum $s, the host's $hs"; rc=1; }; done
done
exit $rc
