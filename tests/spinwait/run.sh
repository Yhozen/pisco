#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/spinwait/run.sh: does a lifted spin-wait still read the word it waits on? (docs/research/memory-costs.md,
# "A spin-wait hangs".) Lifts two wait loops and runs each in a worker while this thread sets the word:
#   lifted    as the lifter writes them today
#   barrier   with a barrier at each loop head (barrier.py)
#   volatile  with rt/cpu.h's integer guest accesses made volatile
# Then what each fix costs fixtures/bench, in V8's baseline code and in its optimising compiler's.
# Run from the repository root after tests/run.sh build. Environment: RUNS (default 5), WASI_SDK.
set -uo pipefail
out=out/spinwait; mkdir -p "$out/inc"; here=tests/spinwait; RUNS=${RUNS:-5}
W=${WASI_SDK:-$HOME/tools/wasi-sdk-34.0-x86_64-linux}/bin
rustc --edition=2021 -C opt-level=3 -C panic=abort --target=x86_64-unknown-linux-gnu --crate-type=lib --emit=obj -C relocation-model=static "$here/spin.rs" -o "$out/spin.o"
ld -m elf_x86_64 --gc-sections -e wait_pause --undefined=wait_plain "$out/spin.o" -o "$out/spin"
target/release/lifter "$out/spin" "$out/lifted.c" > "$out/lifter.log" 2>&1
python3 "$here/barrier.py" "$out/lifted.c" "$out/barrier.c"
sed 's/^typedef UA(u8) u8a; typedef UA(u16) u16a; typedef UA(u32) u32a; typedef UA(u64) u64a;/typedef volatile UA(u8) u8a; typedef volatile UA(u16) u16a; typedef volatile UA(u32) u32a; typedef volatile UA(u64) u64a;/' rt/cpu.h > "$out/inc/cpu.h"
grep -q 'typedef volatile UA(u8) u8a' "$out/inc/cpu.h" || { echo "rt/cpu.h's access types have moved: update the sed above"; exit 1; }
CF="--target=wasm32-unknown-unknown -matomics -mbulk-memory -msimd128 -mnontrapping-fptoint -msign-ext -O2 -ffreestanding -fno-strict-aliasing -nostdlib -Wno-everything"
LF="-Wl,--no-entry,--export=run,--export=flag_at,--import-memory,--shared-memory,--max-memory=2097152"
"$W/clang" $CF -Irt "$out/lifted.c" "$here/probe.c" $LF -o "$out/spin-lifted.wasm"
"$W/clang" $CF -Irt "$out/barrier.c" "$here/probe.c" $LF -o "$out/spin-barrier.wasm"
"$W/clang" $CF -I"$out/inc" -Irt "$out/lifted.c" "$here/probe.c" $LF -o "$out/spin-volatile.wasm"
for v in lifted barrier volatile; do echo "$v:"; node "$here/wait.mjs" "$out/spin-$v.wasm"; done

# what the two fixes cost the benchmark title
exe=fixtures/bench/target/x86_64-pc-windows-msvc/release/bench.exe
SPLIT=1 tools/build-title.sh "$exe" "$out/title" > "$out/title.log" 2>&1 || { echo "the benchmark title did not build ($out/title.log)"; exit 1; }
python3 "$here/barrier.py" "$out/title/title.c" "$out/title-barrier.c"
TG="--target=wasm32-wasip1-threads -matomics -mbulk-memory -msimd128 -mnontrapping-fptoint -msign-ext"
TF="$TG -mllvm -wasm-enable-sjlj -O2 -fno-strict-aliasing -Wno-everything -DGUEST_BITS=64 -ffreestanding"
build() { # name, lifted file, include flags
  "$W/clang" $TF ${@:3} -c "$2" -o "$out/$1.o"
  "$W/clang" $TG -pthread "$out/$1.o" "$out"/title/rt_*.o "$out/title/imports.gen.o" "$out/title/recipe.gen.o" -o "$out/$1.wasm" -mllvm -wasm-enable-sjlj -lsetjmp \
    -Wno-unused-command-line-argument -Wl,--import-memory,--shared-memory,--initial-memory=67108864,--max-memory=4294967296 \
    -Wl,--export=wasi_thread_start,--export=rt_last_pc,--stack-first,-z,stack-size=8388608,--export=__heap_base; }
build today "$out/title/title.c" -Irt
build barrier "$out/title-barrier.c" -Irt
build volatile "$out/title/title.c" -I"$out/inc" -Irt
fixtures/bench-native/target/release/bench-native > "$out/native.txt"
node tests/memcost/times.mjs "$exe" "$RUNS" "$out/native.txt" "$out"/{today,barrier,volatile}.wasm
NODE_FLAGS=--no-liftoff node tests/memcost/times.mjs "$exe" "$RUNS" "$out/native.txt" "$out"/{today,barrier,volatile}.wasm
