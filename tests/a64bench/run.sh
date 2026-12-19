#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/a64bench/run.sh: fixtures/a64bench (fib, FNV over 64 MB, a heapsort, a float transform the compiler turns into
# NEON, random loads, Objective-C-shaped message sends through a dyld-style stub, C++-shaped virtual calls) built
# for aarch64 Linux, lifted (crates/lifter's AArch64 front end), compiled for this machine with
# tools/perf/a64/aotrt.c and run: each workload's checksum must be the one the same C gives built for this machine
# (host.c). Then, where python3 imports unicorn (Unicorn 2.1.4's C library), tools/aotjit/run.sh: the JIT's profile,
# the mix of JIT and lifted code (LIFTER_A64_JIT, LIFTER_A64_ONLY) and the lift with the call targets the JIT saw
# (LIFTER_A64_TARGETS), each checksum the host's too. The workloads' times are tools/perf/a64/ab.sh's. Needs clang
# with its AArch64 target, ld.lld and the built lifter (LIFTER names another)
set -uo pipefail
R=$(cd "$(dirname "$0")/../.." && pwd); F=$R/fixtures/a64bench; o=$(mktemp -d); trap 'rm -rf "$o"' EXIT
A="-target aarch64-linux-gnu -O2 -ffreestanding -fno-builtin -fno-stack-protector -fno-pic -mno-outline-atomics -march=armv8-a"
clang $A -c "$F/bench.c" -o "$o/bench.o" && clang $A -c "$F/msgsend.S" -o "$o/msgsend.o" &&
  ld.lld -static -e _start -o "$o/bench.a64" "$o/bench.o" "$o/msgsend.o" || exit 1
mkdir "$o/lift" && "${LIFTER:-$R/target/release/lifter}" "$o/bench.a64" "$o/lift/bench.c" || exit 1
clang -O2 -o "$o/host" "$F/host.c" "$F/bench.c" || exit 1
clang -O2 -I"$R/rt" -I"$o/lift" -w -o "$o/lifted" "$R/tools/perf/a64/aotrt.c" "$o"/lift/bench*.c -lm || exit 1
"$o/host" 0 1 2 3 4 5 6 > "$o/host.txt" && "$o/lifted" 0 1 2 3 4 5 6 > "$o/lifted.txt" || { cat "$o/lifted.txt"; exit 1; }
if [ "$(awk '{print $1, $2}' "$o/host.txt")" != "$(awk '{print $1, $2}' "$o/lifted.txt")" ]; then
  echo "a64bench: the lifted checksums are not the host's (workload, checksum, ms):"; paste "$o/host.txt" "$o/lifted.txt"; exit 1
fi
# the same lift with the registers of the chunks that call nothing in locals (LIFTER_A64_LOCALS)
mkdir "$o/liftl" && LIFTER_A64_LOCALS=1 "${LIFTER:-$R/target/release/lifter}" "$o/bench.a64" "$o/liftl/bench.c" > /dev/null || exit 1
clang -O2 -I"$R/rt" -I"$o/liftl" -w -o "$o/liftedl" "$R/tools/perf/a64/aotrt.c" "$o"/liftl/bench*.c -lm || exit 1
"$o/liftedl" 0 1 2 3 4 5 6 > "$o/liftedl.txt" || { cat "$o/liftedl.txt"; exit 1; }
if [ "$(awk '{print $1, $2}' "$o/host.txt")" != "$(awk '{print $1, $2}' "$o/liftedl.txt")" ]; then
  echo "a64bench: with LIFTER_A64_LOCALS=1 the lifted checksums are not the host's:"; paste "$o/host.txt" "$o/liftedl.txt"; exit 1
fi
echo "7 of 7 workloads as the host's, lifted (and with LIFTER_A64_LOCALS=1): $(awk 'BEGIN { split("fib fnv sort float gather objc virt", w) } {printf "%s %s ms\n", w[$1 + 1], $3}' "$o/lifted.txt" | paste -sd, | sed 's/,/, /g')"
if python3 -c 'import unicorn' 2> /dev/null; then
  "$R/tools/aotjit/run.sh" > "$o/aotjit.txt" 2>&1 || { cat "$o/aotjit.txt"; exit 1; }
  echo "the JIT's mix and the lift with its targets as the host's: $(head -1 "$o/aotjit.txt")"
else echo "no Unicorn (pip install unicorn==2.1.4): the JIT's mix not run"; fi
