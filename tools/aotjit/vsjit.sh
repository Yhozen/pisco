#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tools/aotjit/vsjit.sh [rounds]: pisco's lifted code against a simple JIT's, both wasm in Node. fixtures/a64bench
# built for aarch64 Linux, then: translated by tools/aotjit/a2w.py (the stand-in JIT) with the registers in memory,
# in locals, and in locals with the call targets a profile saw; lifted by pisco and compiled by clang, as it is and
# with those targets and -flto; and the same C compiled straight to wasm (direct.wasm). Each workload timed by
# tools/perf/a64/ab.mjs (a fresh instance a run, the median of rounds, default 7); the checksums must agree. The
# targets are tools/aotjit/run.sh's (Unicorn's profile), or the file TARGETS names; with neither, those builds are
# left out. KS picks the workloads (default "0 1 2 4 5 6": float's NEON arithmetic is not a2w.py's). OUT keeps the
# files. Needs clang with its AArch64 and wasm32 targets, ld.lld, wasm-ld, Node 22 or later (NODE), the built
# lifter (LIFTER) and python3 with capstone
set -euo pipefail
R=$(cd "$(dirname "$0")/../.." && pwd); P=$R/tools/perf/a64; F=$R/fixtures/a64bench
L=${LIFTER:-$R/target/release/lifter}
o=${OUT:-$(mktemp -d)}; mkdir -p "$o"
A="-target aarch64-linux-gnu -O2 -ffreestanding -fno-builtin -fno-stack-protector -fno-pic -mno-outline-atomics -march=armv8-a"
clang $A -c "$F/bench.c" -o "$o/bench.o"; clang $A -c "$F/msgsend.S" -o "$o/msgsend.o"
ld.lld -static -e _start -o "$o/bench.a64" "$o/bench.o" "$o/msgsend.o"
W="--target=wasm32 -O2 -ffreestanding -nostdlib -I$P/winc -w -Wl,--no-entry -Wl,--export=run -Wl,--export=setup
  -Wl,--import-undefined -Wl,-z,stack-size=1048576 -Wl,--initial-memory=$((300 << 20))"
clang $W -o "$o/direct.wasm" "$F/direct.c" "$F/bench.c" "$P/wlibc.c"
T=${TARGETS:-}
if [ -z "$T" ] && python3 -c 'import unicorn' 2> /dev/null; then
  OUT="$o/aotjit" ROUNDS=1 LIFTER="$L" "$R/tools/aotjit/run.sh" 0 5 6 > /dev/null; T=$o/aotjit/targets.txt
fi
pisco() { rm -rf "$o/lift-$1"; mkdir "$o/lift-$1"; env "${@:3}" "$L" "$o/bench.a64" "$o/lift-$1/bench.c" > /dev/null 2>&1
  clang $W -msimd128 -mbulk-memory $2 -I"$R/rt" -I"$o/lift-$1" -o "$o/pisco-$1.wasm" "$P/aotrt.c" "$P/wlibc.c" "$o/lift-$1"/bench*.c; }
a2w() { env "${@:2}" python3 "$R/tools/aotjit/a2w.py" "$o/bench.a64" "$o/jit-$1.wasm" 2> /dev/null; }
pisco plain ""; a2w memregs MEMREGS=1; a2w locals
mods="direct.wasm jit-memregs.wasm jit-locals.wasm"
if [ -n "$T" ]; then
  pisco targets -flto LIFTER_A64_TARGETS="$T"; a2w targets TARGETS="$T"
  mods="$mods jit-targets.wasm pisco-plain.wasm pisco-targets.wasm"
else mods="$mods pisco-plain.wasm"; fi
cd "$o" && KS=${KS:-0 1 2 4 5 6} "${NODE:-node}" "$P/ab.mjs" "${1:-7}" $mods
