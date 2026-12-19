#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/a64xregs/run.sh: LIFTER_A64_XREGS=scalar, x0-x30 as 32 globals of their own instead of the array X. Each lift
# is compiled for this machine with tools/perf/a64/aotrt.c. fixtures/a64xregs (svc #0x80 between register writes and
# reads, with svc.c's SVC80) lifted as it is and with the option: work(k) must be k * 3 + 6 for both. Then, with the
# option, fixtures/a64copy with the host doing its memcpy and memset (LIFTER_A64_HLE) and fixtures/a64bench, as it is
# and with LIFTER_A64_FLAGS=abi: their checksums must be the host's. Then, where python3 imports unicorn,
# tools/aotjit/run.sh with the option: the JIT's mix (a_jit and a_run hand the registers over) as the host's. Needs
# clang with its AArch64 target, ld.lld, nm and the built lifter (LIFTER names another)
set -uo pipefail
R=$(cd "$(dirname "$0")/../.." && pwd); H=$R/tests/a64xregs; o=$(mktemp -d); trap 'rm -rf "$o"' EXIT
L=${LIFTER:-$R/target/release/lifter}
A="-target aarch64-linux-gnu -O2 -ffreestanding -fno-builtin -fno-stack-protector -fno-pic -mno-outline-atomics -march=armv8-a"
x=LIFTER_A64_XREGS=scalar
lift() { mkdir "$o/$1" && env "${@:4}" "$L" "$2" "$o/$1/$3.c" >> "$o/lift.txt" 2>&1 || { cat "$o/lift.txt"; exit 1; }; }
bin() { clang -O2 -I"$R/rt" -I"$o/$1" -w -o "$o/$1.bin" "${@:3}" "$o/$1/$2"*.c -lm || exit 1; }
clang $A -c "$R/fixtures/a64xregs/svc.S" -o "$o/svc.o" && ld.lld -static -e work -o "$o/svc.a64" "$o/svc.o" || exit 1
clang -O2 -I"$R/rt" -w -DSVC80=SVC80_stops -c "$R/tools/perf/a64/aotrt.c" -o "$o/aotrt-svc.o" || exit 1
lift svc "$o/svc.a64" svc; lift svcx "$o/svc.a64" svc $x
grep -q 'X\[' "$o"/svcx/svc_*.c && { echo "a64xregs: the lift with $x still names X[]"; exit 1; }
want="0 0000000000000006
1 0000000000000009
7 000000000000001b"
for v in svc svcx; do
  bin $v svc "$o/aotrt-svc.o" "$H/svc.c"
  got=$("$o/$v.bin" 0 1 7 | awk '{print $1, $2}')
  [ "$got" = "$want" ] || { echo "a64xregs: work(k) lifted ($v) is not k * 3 + 6 (k, result):"; paste <(echo "$want") <(echo "$got"); exit 1; }
done
F=$R/fixtures/a64copy
clang $A -c "$F/copy.c" -o "$o/copy.o" && clang $A -c "$F/copy.S" -o "$o/S.o" && ld.lld -static -e work -o "$o/copy.a64" "$o/copy.o" "$o/S.o" || exit 1
nm "$o/copy.a64" | awk '$3 == "cpy" { print $1, "memcpy" } $3 == "fill" { print $1, "memset" }' > "$o/hle.txt"
lift copy "$o/copy.a64" copy; lift copyx "$o/copy.a64" copy $x LIFTER_A64_HLE="$o/hle.txt"
grep -q 'A_HLE_memcpy' "$o"/copyx/copy_*.c || { echo "a64xregs: the lift with $x and LIFTER_A64_HLE does not call A_HLE_memcpy"; exit 1; }
for v in copy copyx; do bin $v copy "$R/tools/perf/a64/aotrt.c"; done
[ "$("$o/copy.bin" 30 | awk '{print $2}')" = "$("$o/copyx.bin" 30 | awk '{print $2}')" ] ||
  { echo "a64xregs: fixtures/a64copy lifted and lifted with $x and the host's memcpy and memset differ"; exit 1; }
F=$R/fixtures/a64bench
clang $A -c "$F/bench.c" -o "$o/bench.o" && clang $A -c "$F/msgsend.S" -o "$o/msgsend.o" &&
  ld.lld -static -e _start -o "$o/bench.a64" "$o/bench.o" "$o/msgsend.o" || exit 1
clang -O2 -o "$o/host" "$F/host.c" "$F/bench.c" && "$o/host" 0 1 2 3 4 5 6 | awk '{print $1, $2}' > "$o/host.txt" || exit 1
lift bench "$o/bench.a64" bench $x; lift benchf "$o/bench.a64" bench $x LIFTER_A64_FLAGS=abi
for v in bench benchf; do
  bin $v bench "$R/tools/perf/a64/aotrt.c"
  "$o/$v.bin" 0 1 2 3 4 5 6 > "$o/$v.txt" || { cat "$o/$v.txt"; exit 1; }
  [ "$(awk '{print $1, $2}' "$o/$v.txt")" = "$(cat "$o/host.txt")" ] ||
    { echo "a64xregs: a64bench lifted with $x ($v) is not the host's (workload, checksum):"; paste "$o/host.txt" "$o/$v.txt"; exit 1; }
done
# with the JIT (LIFTER_A64_JIT, LIFTER_A64_NORET) and the flags local too, the flags go to the globals before a_jit
# runs, and are not written over with the chunk's after it: a_jit's code sets them, and may branch on into lifted code
lift benchj "$o/bench.a64" bench $x LIFTER_A64_FLAGS=abi LIFTER_A64_JIT=1 LIFTER_A64_NORET=1
grep -q 'a_jit(pc)' "$o"/benchj/bench*.c || { echo "a64xregs: the lift with the JIT and NORET has no a_jit call"; exit 1; }
if grep -q 'a_jit(pc);a_xload();{A_FLAGS_OUT' "$o"/benchj/bench*.c || grep -o 'if(pc>=[^{]*{[^}]*a_jit(pc)' "$o"/benchj/bench*.c | grep -vq 'A_FLAGS_OUT;a_xsave();u64 r_=a_jit(pc)'; then
  echo "a64xregs: with $x, the flags local and the JIT, a chunk writes its flags back after a_jit, not before:"; grep -oh '.\{0,40\}a_jit(pc).\{0,40\}' "$o"/benchj/bench*.c | head -3; exit 1
fi
echo "work(k) through svc #0x80 lifted and with $x; a64copy with the host's memcpy and a64bench (also with the flags local) as the host's: $(awk 'BEGIN { split("fib fnv sort float gather objc virt", w) } {printf "%s %s ms\n", w[$1 + 1], $3}' "$o/bench.txt" | paste -sd, | sed 's/,/, /g')"
if python3 -c 'import unicorn' 2> /dev/null; then
  LIFTER_A64_XREGS=scalar ROUNDS=1 "$R/tools/aotjit/run.sh" 0 5 6 > "$o/aotjit.txt" 2>&1 || { cat "$o/aotjit.txt"; exit 1; }
  echo "the JIT's mix and the lift with its targets, with $x, as the host's: $(head -1 "$o/aotjit.txt")"
else echo "no Unicorn (pip install unicorn==2.1.4): the JIT's mix not run"; fi
