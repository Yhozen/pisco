#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/regsum/linux.sh: the resume switch of a Linux title's functions, measured with the Linux runtime
# (docs/research/register-summaries.md). Builds tests/regsum/linux-bench.rs (fixtures/bench's workloads and a
# helper called in a loop) as a static ELF, lifts it, and times the lifted code as it is, with the switch moved to
# a cold copy (resume_split.py), with the Cpu pointer declared noescape, with the registers in locals (locals.py)
# and with the register summaries; in V8's baseline code, then in its optimising compiler's. Run from the
# repository root after cargo build --release -p pisco -p pisco-lifter. Environment: RUNS (default 5), WASI_SDK.
set -euo pipefail
out=out/regsum/linux; RUNS=${RUNS:-5}; mkdir -p "$out"
W=${WASI_SDK:-$HOME/tools/wasi-sdk-34.0-x86_64-linux}/bin
rustc --edition=2021 -C opt-level=3 -C panic=abort --target=x86_64-unknown-linux-gnu -C relocation-model=static \
  -C link-args="-nostartfiles -nostdlib -static -no-pie -Wl,--gc-sections" tests/regsum/linux-bench.rs -o "$out/bench" 2>/dev/null
SPLIT=1 tools/build-title.sh "$out/bench" "$out/title" > "$out/title.log" 2>&1
. "$out/title/title.env"
python3 tests/regsum/resume_split.py "$out/title/title.c" "$out/split.c"
python3 tests/regsum/locals.py "$out/title/title.c" "$out/locals.c"
# noescape: the runtime's functions and the lifted ones do not keep the Cpu pointer, so a guest store cannot reach it
mkdir -p "$out/inc"
sed -E '/^(struct Cpu; )?void rt_(pc|call|dispatch|syscall|longjmp|cpuid)\(/ s/Cpu \*c/Cpu *c __attribute__((noescape))/' rt/cpu.h > "$out/inc/cpu.h"
noescape() { sed -E 's/\(Cpu\*c\)/(Cpu*c __attribute__((noescape)))/; s/\(Cpu\*__restrict c\)/(Cpu*__restrict c __attribute__((noescape)))/' "$1" > "$2"; }
noescape "$out/title/title.c" "$out/noescape.c"; noescape "$out/split.c" "$out/split-noescape.c"
python3 tests/regsum/summarize.py "$out/title/title.c" "$out/summarized.c" "$out/wrapped.c" 2> "$out/summaries.txt"
TG="--target=wasm32-wasip1-threads -matomics -mbulk-memory -msimd128 -mnontrapping-fptoint -msign-ext"
CF="$TG -mllvm -wasm-enable-sjlj -O2 -fno-strict-aliasing -Irt -Wno-everything -DGUEST_BITS=64 -DGUEST_LINUX=1"
MV="-mmultivalue -Xclang -target-abi -Xclang experimental-mv"
# the layout tools/build-title.sh gives a program that loads low
stack=$(( IMAGE_LOW < 0x800000 ? IMAGE_LOW : 0x800000 )); stack=$(( stack & ~0xFFFF ))
LAYOUT="--stack-first,-z,stack-size=$stack,--global-base=$(( (IMAGE_HIGH + 0xFFFFF) & ~0xFFFFF ))"
"$W/clang" $CF $MV -c rt/builtins.c -o "$out/builtins-mv.o"
link() { # name, builtins object
  "$W/clang" $TG -pthread "$out/$1.o" "$2" $(ls "$out"/title/rt_*.o | grep -v rt_builtins.o) "$out/title/imports.gen.o" "$out/title/recipe.gen.o" -o "$out/$1.wasm" \
    -mllvm -wasm-enable-sjlj -lsetjmp -Wno-unused-command-line-argument \
    -Wl,--import-memory,--shared-memory,--initial-memory=67108864,--max-memory=4294967296,--export=wasi_thread_start,--export=rt_last_pc,$LAYOUT \
    -Wl,--export=__heap_base 2>/dev/null; }
for v in split locals; do "$W/clang" $CF -ffreestanding -c "$out/$v.c" -o "$out/$v.o"; link $v "$out/title/rt_builtins.o"; done
for v in noescape split-noescape; do "$W/clang" $CF -I"$out/inc" -ffreestanding -c "$out/$v.c" -o "$out/$v.o"; link $v "$out/title/rt_builtins.o"; done
"$W/clang" $CF -ffreestanding $MV -c "$out/wrapped.c" -o "$out/wrapped-mv.o"; link wrapped-mv "$out/builtins-mv.o"
cp "$out/title/title.wasm" "$out/today.wasm"
"$out/bench" > "$out/native.txt"; cat "$out/native.txt"
mods=$(echo "$out"/{today,split,noescape,split-noescape,locals,wrapped-mv}.wasm)
node tests/memcost/times.mjs "$out/bench" "$RUNS" "$out/native.txt" $mods
NODE_FLAGS=--no-liftoff node tests/memcost/times.mjs "$out/bench" "$RUNS" "$out/native.txt" $mods
echo "code: $(stat -c %s "$out/title/title.c.o") bytes as lifted, $(stat -c %s "$out/split.o") with the cold copies"
