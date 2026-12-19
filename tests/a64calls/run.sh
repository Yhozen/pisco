#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/a64calls/run.sh: a function that makes 2,000 calls, built for aarch64 Linux and lifted (crates/lifter's AArch64
# front end) without options. Its checksum, lifted and compiled for this machine with tools/perf/a64/aotrt.c, must be
# the one the same C gives built for this machine; a call that does not come back where it was made from must return
# from the chunk rather than jump to its dispatch switch (2,000 edges into one block, which clang compiles for wasm in
# minutes); and the chunk compiled for wasm32 within a minute. Then, where python3 imports capstone, tools/multiisa/a2c/a2c.py
# must write the same C as the lifter (LIFTER_A2C_NAMES=1) for that program and for fixtures/a64bench. Needs clang
# with its AArch64 and wasm32 targets, ld.lld and the built lifter (LIFTER names another)
set -uo pipefail
R=$(cd "$(dirname "$0")/../.." && pwd); L=${LIFTER:-$R/target/release/lifter}; o=$(mktemp -d); trap 'rm -rf "$o"' EXIT
A="-target aarch64-linux-gnu -O2 -ffreestanding -fno-builtin -fno-stack-protector -fno-pic -mno-outline-atomics -march=armv8-a"
{ echo 'typedef unsigned long long u64;'
  echo '__attribute__((noinline)) u64 g(u64 r, u64 i) { return (r ^ i) * 0x9e3779b97f4a7c15ULL + (r >> 7); }'
  echo '__attribute__((noinline)) u64 wide(u64 r) {'; for i in $(seq 0 1999); do echo "  r += g(r, $i);"; done; echo '  return r;'; echo '}'
  echo 'u64 work(u64 k) { u64 r = 0; for (u64 j = 0; j <= k; j++) r += wide(r + j); return r; }'; } > "$o/calls.c"
clang $A -c "$o/calls.c" -o "$o/calls.o" && clang $A -c "$R/fixtures/a64bench/msgsend.S" -o "$o/msgsend.o" &&
  ld.lld -static -e _start -o "$o/calls.a64" "$o/calls.o" "$o/msgsend.o" || exit 1
mkdir "$o/lift" && "$L" "$o/calls.a64" "$o/lift/calls.c" > "$o/lift.log" 2>&1 || { cat "$o/lift.log"; exit 1; }
clang -O2 -o "$o/host" "$R/fixtures/a64bench/host.c" "$o/calls.c" 2> /dev/null || exit 1
clang -O2 -I"$R/rt" -I"$o/lift" -w -o "$o/lifted" "$R/tools/perf/a64/aotrt.c" "$o"/lift/calls*.c -lm || exit 1
"$o/host" 0 3 > "$o/host.txt" && "$o/lifted" 0 3 > "$o/lifted.txt" || { cat "$o/lifted.txt"; exit 1; }
if [ "$(awk '{print $1, $2}' "$o/host.txt")" != "$(awk '{print $1, $2}' "$o/lifted.txt")" ]; then
  echo "a64calls: the lifted checksums are not the host's:"; paste "$o/host.txt" "$o/lifted.txt"; exit 1
fi
# the lifted file with the most calls holds wide's chunk; no call in any file may jump to its chunk's switch
f=$(grep -c 'if(UNLIKELY(r_!=' "$o"/lift/calls_*.c | sort -t: -k2 -n | tail -1 | cut -d: -f1)
[ -n "$f" ] || { echo "a64calls: no lifted file with calls"; exit 1; }
n=$(cat "$o"/lift/calls_*.c | grep -o 'if(UNLIKELY(r_!=0x[0-9a-f]*ULL)){pc=r_;goto dispatch;}' | wc -l)
[ "$n" = 0 ] || { echo "a64calls: $n calls jump to the chunk's dispatch switch when they come back elsewhere, rather than return"; exit 1; }
s=$(date +%s%N); timeout 60 clang --target=wasm32 -O2 -ffreestanding -nostdlib -I"$R/tools/perf/a64/winc" -w -msimd128 -mbulk-memory \
  -I"$R/rt" -I"$o/lift" -c "$f" -o "$o/wide.o" || { echo "a64calls: clang took more than a minute on the lift of a function with 2,000 calls"; exit 1; }
echo "a function with 2,000 calls: its checksums as the host's, its chunk compiled for wasm32 in $(awk -v m="$(( ($(date +%s%N) - s) / 1000000 ))" 'BEGIN { printf "%.1f", m / 1000 }') s"
if python3 -c 'import capstone' 2> /dev/null; then
  F=$R/fixtures/a64bench
  clang $A -c "$F/bench.c" -o "$o/bench.o" && ld.lld -static -e _start -o "$o/bench.a64" "$o/bench.o" "$o/msgsend.o" || exit 1
  for p in calls bench; do
    mkdir "$o/r$p" "$o/p$p"
    LIFTER_A2C_NAMES=1 "$L" "$o/$p.a64" "$o/r$p/$p.c" > "$o/r$p.log" 2>&1 || { cat "$o/r$p.log"; exit 1; }
    python3 "$R/tools/multiisa/a2c/a2c.py" "$o/$p.a64" "$o/p$p/$p.c" > "$o/p$p.log" 2>&1 || { cat "$o/p$p.log"; exit 1; }
    diff -r "$o/p$p" "$o/r$p" > "$o/$p.diff" || { head -20 "$o/$p.diff"; echo "a64calls: a2c.py and the lifter wrote different C for $p"; exit 1; }
  done
  echo "a2c.py writes the lifter's C for it and for fixtures/a64bench"
else echo "no capstone for python3 (pip install capstone): a2c.py not compared"; fi
