#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/a64flags/run.sh: LIFTER_A64_FLAGS=abi, the condition flags in each chunk's locals. fixtures/a64flags (a compare
# whose flags fall through into another function's code, so into another chunk) built for aarch64 Linux, lifted as it
# is and with the flags local, both compiled for this machine with tools/perf/a64/aotrt.c: work(k) must give what the
# fixture says for each k. Then fixtures/a64bench lifted with the flags local: each workload's checksum must be the
# host's. Needs clang with its AArch64 target, ld.lld and the built lifter (LIFTER names another)
set -uo pipefail
R=$(cd "$(dirname "$0")/../.." && pwd); o=$(mktemp -d); trap 'rm -rf "$o"' EXIT
L=${LIFTER:-$R/target/release/lifter}
A="-target aarch64-linux-gnu -O2 -ffreestanding -fno-builtin -fno-stack-protector -fno-pic -mno-outline-atomics -march=armv8-a"
clang $A -c "$R/fixtures/a64flags/flags.S" -o "$o/flags.o" && ld.lld -static -e work -o "$o/flags.a64" "$o/flags.o" || exit 1
mkdir "$o/plain" "$o/abi" && "$L" "$o/flags.a64" "$o/plain/flags.c" > "$o/lift.txt" 2>&1 &&
  LIFTER_A64_FLAGS=abi "$L" "$o/flags.a64" "$o/abi/flags.c" >> "$o/lift.txt" 2>&1 || { cat "$o/lift.txt"; exit 1; }
grep -q 'A_FLAGS_OUT' "$o"/abi/flags_*.c || { echo "a64flags: the lift with LIFTER_A64_FLAGS=abi keeps no flags local"; exit 1; }
want="0 0000000000000000
3 0000000000000003
4 0000000000000004
5 0000000000000005
6 0000000000000005
1000 0000000000000005"
for v in plain abi; do
  clang -O2 -I"$R/rt" -I"$o/$v" -w -o "$o/$v.bin" "$R/tools/perf/a64/aotrt.c" "$o/$v"/flags*.c -lm || exit 1
  got=$("$o/$v.bin" 0 3 4 5 6 1000 | awk '{print $1, $2}')
  [ "$got" = "$want" ] || { echo "a64flags: work(k) lifted ($v) is not the fixture's (k, result):"; paste <(echo "$want") <(echo "$got"); exit 1; }
done
F=$R/fixtures/a64bench
clang $A -c "$F/bench.c" -o "$o/bench.o" && clang $A -c "$F/msgsend.S" -o "$o/msgsend.o" &&
  ld.lld -static -e _start -o "$o/bench.a64" "$o/bench.o" "$o/msgsend.o" || exit 1
mkdir "$o/bench" && LIFTER_A64_FLAGS=abi "$L" "$o/bench.a64" "$o/bench/bench.c" > "$o/lift.txt" 2>&1 || { cat "$o/lift.txt"; exit 1; }
clang -O2 -o "$o/host" "$F/host.c" "$F/bench.c" && clang -O2 -I"$R/rt" -I"$o/bench" -w -o "$o/lifted" "$R/tools/perf/a64/aotrt.c" "$o"/bench/bench*.c -lm || exit 1
"$o/host" 0 1 2 3 4 5 6 > "$o/host.txt" && "$o/lifted" 0 1 2 3 4 5 6 > "$o/lifted.txt" || { cat "$o/lifted.txt"; exit 1; }
if [ "$(awk '{print $1, $2}' "$o/host.txt")" != "$(awk '{print $1, $2}' "$o/lifted.txt")" ]; then
  echo "a64flags: a64bench lifted with the flags local is not the host's (workload, checksum, ms):"; paste "$o/host.txt" "$o/lifted.txt"; exit 1
fi
echo "work(k) as the fixture says, lifted and with the flags local; a64bench's 7 checksums as the host's with the flags local: $(awk 'BEGIN { split("fib fnv sort float gather objc virt", w) } {printf "%s %s ms\n", w[$1 + 1], $3}' "$o/lifted.txt" | paste -sd, | sed 's/,/, /g')"
