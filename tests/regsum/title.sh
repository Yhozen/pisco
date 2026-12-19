#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/regsum/title.sh: the register-summary transform on a whole title, fixtures/bench, with the real runtime
# (docs/research/register-summaries.md). Run from the repository root after tests/run.sh build (or cargo build
# --release in fixtures/bench and -p pisco -p pisco-lifter). Prints each build's five workloads, best of RUNS:
# as lifted, with the registers in locals (locals.py), and with the summaries.
set -euo pipefail
exe=fixtures/bench/target/x86_64-pc-windows-msvc/release/bench.exe; out=out/regsum/title; RUNS=${RUNS:-5}
W=${WASI_SDK:-$HOME/tools/wasi-sdk-34.0-x86_64-linux}/bin
SPLIT=1 tools/build-title.sh "$exe" "$out" > "$out.log" 2>&1
python3 tests/regsum/summarize.py "$out/title.c" "$out/summarized.c" "$out/wrapped.c" 2> "$out/summaries.txt"
TG="--target=wasm32-wasip1-threads -matomics -mbulk-memory -msimd128 -mnontrapping-fptoint -msign-ext"
CF="$TG -mllvm -wasm-enable-sjlj -O2 -fno-strict-aliasing -Irt -Wno-everything -DGUEST_BITS=64"
# multivalue returns are a whole-module ABI in C: compiler-rt's __multi3, which rt/builtins.c defines, changes too
MV="-mmultivalue -Xclang -target-abi -Xclang experimental-mv"
"$W/clang" $CF $MV -c rt/builtins.c -o "$out/builtins-mv.o"
others=$(ls "$out"/rt_*.o | grep -v rt_builtins.o)
for v in summarized wrapped; do
  "$W/clang" $CF -ffreestanding $MV -c "$out/$v.c" -o "$out/$v.o"
  "$W/clang" $TG -pthread "$out/$v.o" "$out/builtins-mv.o" $others "$out/imports.gen.o" "$out/recipe.gen.o" -o "$out/$v.wasm" \
    -mllvm -wasm-enable-sjlj -lsetjmp -Wl,--import-memory,--shared-memory,--initial-memory=67108864,--max-memory=4294967296 \
    -Wl,--export=wasi_thread_start,--export=rt_last_pc,--stack-first,-z,stack-size=8388608,--export=__heap_base 2>/dev/null
done
python3 tests/regsum/locals.py "$out/title.c" "$out/locals.c"
"$W/clang" $CF -ffreestanding -c "$out/locals.c" -o "$out/locals.o"
"$W/clang" $TG -pthread "$out/locals.o" "$out"/rt_*.o "$out/imports.gen.o" "$out/recipe.gen.o" -o "$out/locals.wasm" \
  -mllvm -wasm-enable-sjlj -lsetjmp -Wl,--import-memory,--shared-memory,--initial-memory=67108864,--max-memory=4294967296 \
  -Wl,--export=wasi_thread_start,--export=rt_last_pc,--stack-first,-z,stack-size=8388608,--export=__heap_base 2>/dev/null
fixtures/bench-native/target/release/bench-native > "$out/native.txt"; cat "$out/native.txt"
# V8's baseline code for the loops (each is entered once), then its optimising compiler's (tests/memcost/times.mjs)
node tests/memcost/times.mjs "$exe" "$RUNS" "$out/native.txt" "$out"/{title,locals,summarized,wrapped}.wasm
NODE_FLAGS=--no-liftoff node tests/memcost/times.mjs "$exe" "$RUNS" "$out/native.txt" "$out"/{title,locals,summarized,wrapped}.wasm
