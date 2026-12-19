#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tools/aotjit/hybrid.sh [rounds]: the AOT plus JIT mix in one wasm process, on fixtures/a64bench in Node. The JIT is
# tools/aotjit/a2w.py (it translates every function, quickly and simply); pisco lifts the hot chunks only
# (LIFTER_A64_JIT=1 LIFTER_A64_ONLY, with the call targets seen: LIFTER_A64_TARGETS) and clang compiles them with
# -flto. The lifted module owns the memory and the registers; the JIT's module uses them (a2w.py's HYBRID) and calls
# a hot function through that chunk's own export, and the lifted code calls the JIT's through a table slot
# (tools/aotjit/hy.c, hyb.mjs): wasm to wasm both ways. The two meet only at calls and returns, where the AAPCS64
# keeps no flags, so the flags stay each module's own: shared, they would cost the lifted code a quarter or more.
# Prints each workload's median ms (of rounds, default 5) for the JIT alone, everything lifted (with the targets and
# -flto) and the mix; fails when a checksum differs. The hot chunks and the targets are tools/aotjit/run.sh's
# profile (Unicorn's), or the files HOT and TARGETS name. KS picks the workloads (default all but float, whose NEON
# arithmetic is not a2w.py's). OUT keeps the files. Needs clang with its AArch64 and wasm32 targets, ld.lld,
# wasm-ld, Node 22 or later (NODE), the built lifter (LIFTER), python3 with capstone, and for the profile Unicorn
set -euo pipefail
R=$(cd "$(dirname "$0")/../.." && pwd); P=$R/tools/perf/a64; T=$R/tools/aotjit; F=$R/fixtures/a64bench
L=${LIFTER:-$R/target/release/lifter}
o=${OUT:-$(mktemp -d)}; mkdir -p "$o"; cd "$o"
A="-target aarch64-linux-gnu -O2 -ffreestanding -fno-builtin -fno-stack-protector -fno-pic -mno-outline-atomics -march=armv8-a"
clang $A -c "$F/bench.c" -o bench.o; clang $A -c "$F/msgsend.S" -o msgsend.o; ld.lld -static -e _start -o bench.a64 bench.o msgsend.o
W="--target=wasm32 -O2 -ffreestanding -nostdlib -I$P/winc -w -Wl,--no-entry -Wl,--export=run -Wl,--export=setup
  -Wl,--import-undefined -Wl,-z,stack-size=1048576 -Wl,--initial-memory=$((300 << 20)) -msimd128 -mbulk-memory"
if [ -n "${HOT:-}" ]; then cp "$HOT" hot.txt; tg=${TARGETS:-}
elif python3 -c 'import unicorn' 2> /dev/null; then
  OUT="$o/prof" ROUNDS=1 LIFTER="$L" "$T/run.sh" 0 1 2 4 5 6 > /dev/null; cp prof/hot.txt hot.txt; tg=$o/prof/targets.txt
else echo "hybrid.sh: name the hot chunks (HOT, and TARGETS), or pip install unicorn==2.1.4 for the profile" >&2; exit 1; fi
lift() { rm -rf "$1"; mkdir "$1"; env LIFTER_A64_TARGETS="$tg" "${@:2}" "$L" bench.a64 "$1/bench.c" > /dev/null 2>&1; }
lift full; grep -ho '^u64 c_[0-9a-f]*' full/bench*.c | sed 's/u64 c_//' | sort > chunks.txt
# a hot address counts as the chunk it is in (pisco's chunks can hold more than one function)
python3 -c 'import sys; c = sorted(int(w, 16) for w in open(sys.argv[1]).read().split())
print("\n".join(sorted({"%x" % max(x for x in c if x <= int(w, 16)) for w in open(sys.argv[2]).read().split()})))' chunks.txt hot.txt > hot.chunks
mv hot.chunks hot.txt
clang $W -flto -I"$R/rt" -Ifull -o pisco.wasm "$P/aotrt.c" "$P/wlibc.c" full/bench*.c
python3 "$T/a2w.py" bench.a64 jit.wasm 2> /dev/null
# the mix: the hot chunks lifted, each with an export h_<hex> that the JIT calls; then the JIT module on its layout
lift mix LIFTER_A64_JIT=1 LIFTER_A64_ONLY=hot.txt
{ echo '#include "bench_a64.h"'; for a in $(cat hot.txt); do echo "u64 h_$a(u64 pc) { return c_$a(pc); }"; done; } > mix/h.c
clang $W -flto $(for a in $(cat hot.txt); do printf -- '-Wl,--export=h_%s ' "$a"; done) -Wl,--export=a_run \
  -Wl,--export=a_jit_fn -Wl,--export=G -Wl,--export=X -Wl,--export=SP -Wl,--export=VR -Wl,--export=__heap_base \
  -Wl,--export-table -Wl,--growable-table -I"$R/rt" -Imix -o mix-lifted.wasm "$P/aotrt.c" "$P/wlibc.c" "$T/hy.c" mix/bench*.c mix/h.c
"${NODE:-node}" "$T/hyb.mjs" layout mix-lifted.wasm > layout.txt
HYBRID=layout.txt HOT=hot.txt CHUNKS=chunks.txt python3 "$T/a2w.py" bench.a64 mix-jit.wasm 2> /dev/null
KS=${KS:-0 1 2 4 5 6} "${NODE:-node}" "$T/hyb.mjs" "${1:-5}" jit=jit.wasm lifted=pisco.wasm mix=mix-lifted.wasm,mix-jit.wasm
