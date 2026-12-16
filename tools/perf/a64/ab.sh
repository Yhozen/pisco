#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tools/perf/a64/ab.sh <lifter> <lifter> [rounds]: fixtures/a64bench lifted by each lifter (two builds of
# crates/lifter, say main's and a branch's) and compiled to wasm with tools/perf/a64/aotrt.c, beside the same C
# compiled straight to wasm (direct.wasm: what the lifted code could be at best), each workload timed in Node
# (ab.mjs: a fresh instance a run, the modules in turn, the median of rounds, default 5). The lifted ones' checksums
# must agree. Needs clang with its AArch64 and wasm32 targets, ld.lld, wasm-ld and Node 22 or later (NODE names one).
# OUT keeps the files (default a temporary directory); KS picks the workloads ("0 5 6": fib, objc, virt); CFLAGS
# are added to the lifted code's (say -flto)
set -euo pipefail
R=$(cd "$(dirname "$0")/../../.." && pwd); P=$R/tools/perf/a64; F=$R/fixtures/a64bench
[ $# -ge 2 ] || { echo "usage: $0 <lifter> <lifter> [rounds]"; exit 2; }
o=${OUT:-$(mktemp -d)}; mkdir -p "$o"
A="-target aarch64-linux-gnu -O2 -ffreestanding -fno-builtin -fno-stack-protector -fno-pic -mno-outline-atomics -march=armv8-a"
clang $A -c "$F/bench.c" -o "$o/bench.o"; clang $A -c "$F/msgsend.S" -o "$o/msgsend.o"
ld.lld -static -e _start -o "$o/bench.a64" "$o/bench.o" "$o/msgsend.o"
W="--target=wasm32 -O2 -ffreestanding -nostdlib -I$P/winc -w -Wl,--no-entry -Wl,--export=run -Wl,--export=setup
  -Wl,--import-undefined -Wl,-z,stack-size=1048576 -Wl,--initial-memory=$((300 << 20))"
clang $W -o "$o/direct.wasm" "$F/direct.c" "$F/bench.c" "$P/wlibc.c"
la=$1 lb=$2
for s in a b; do
  if [ $s = a ]; then l=$la; else l=$lb; fi
  rm -rf "$o/lift-$s"; mkdir "$o/lift-$s"; "$l" "$o/bench.a64" "$o/lift-$s/bench.c" > /dev/null
  clang $W -I"$R/rt" -I"$o/lift-$s" ${CFLAGS:-} -o "$o/lifted-$s.wasm" "$P/aotrt.c" "$P/wlibc.c" "$o/lift-$s"/bench*.c
done
cd "$o" && KS=${KS:-0 1 2 3 4 5 6} "${NODE:-node}" "$P/ab.mjs" "${3:-5}" direct.wasm lifted-a.wasm lifted-b.wasm
