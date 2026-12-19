#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/regsum/run.sh: the register-summary experiment (docs/research/register-summaries.md). Run from the
# repository root; needs wasi-sdk (tools/setup-toolchain.sh wasi), rustc with the wasm32-unknown-unknown target, Node.
# FIB and MIX set the work (default fib(35), 300M calls of mix).
set -euo pipefail
out=out/regsum; mkdir -p "$out"
W=${WASI_SDK:-$HOME/tools/wasi-sdk-34.0-x86_64-linux}/bin
FIB=${FIB:-35}; MIX=${MIX:-300000000}
cargo build -q --release -p pisco-lifter
RS="--edition=2021 -C opt-level=3 -C panic=abort"
rustc $RS --target=x86_64-unknown-linux-gnu --crate-type=lib --emit=obj -C relocation-model=static tests/regsum/work.rs -o "$out/work.o"
ld -m elf_x86_64 --gc-sections -e run_fib --undefined=loop_mix "$out/work.o" -o "$out/work"
target/release/lifter "$out/work" "$out/lifted.c" > "$out/lifter.log" 2>&1
python3 tests/regsum/summarize.py "$out/lifted.c" "$out/summarized.c" "$out/wrapped.c" "$out/abi.c" sysv
python3 tests/regsum/resume_split.py "$out/lifted.c" "$out/split.c"
python3 tests/regsum/locals.py "$out/lifted.c" "$out/locals.c"
rustc $RS --target=wasm32-unknown-unknown --crate-type=cdylib tests/regsum/work.rs -o "$out/compiled.wasm"
rustc $RS --cfg native -C target-cpu=x86-64 tests/regsum/work.rs -o "$out/native" 2>/dev/null
# the lifted code's flags (tools/build-title.sh's), without threads: the probe has no runtime
CF="--target=wasm32-unknown-unknown -mbulk-memory -msimd128 -mnontrapping-fptoint -msign-ext -O2 -ffreestanding -fno-strict-aliasing -nostdlib -Irt -Wno-everything"
LF="-Wl,--no-entry,--export=run,--export=state,--export=stack_base"
build() { # name, lifted file, extra flags
  "$W/clang" $CF ${@:3} "$2" tests/regsum/probe.c $LF -o "$out/$1.wasm"; }
build lifted "$out/lifted.c"
build summarized "$out/summarized.c"
build summarized-mv "$out/summarized.c" -mmultivalue -Xclang -target-abi -Xclang experimental-mv
build wrapped-mv "$out/wrapped.c" -mmultivalue -Xclang -target-abi -Xclang experimental-mv
build abi "$out/abi.c"          # callee-saved registers and rsp kept: few returns, so C's struct return or none
build abi-mv "$out/abi.c" -mmultivalue -Xclang -target-abi -Xclang experimental-mv
build split "$out/split.c"      # the lifted code as it is, its resume switch in a cold copy
build locals "$out/locals.c"    # registers in locals, all sixteen copied out and back around each call
# a callee the caller cannot inline, as when it sits in another of the lifter's --split files (no LTO)
for v in lifted summarized wrapped abi split locals; do sed -E 's/^(static [A-Za-z0-9_]+ (s|w|fo)_[0-9a-f]+\(.*\{|(static __attribute__\(\(cold,noinline\)\) )?void fr?_[0-9a-f]+\(Cpu\*__restrict c\)\{)/__attribute__((noinline)) \1/' "$out/$v.c" > "$out/$v-noinline.c"; done
build lifted-noinline "$out/lifted-noinline.c"
build summarized-noinline "$out/summarized-noinline.c"
build summarized-mv-noinline "$out/summarized-noinline.c" -mmultivalue -Xclang -target-abi -Xclang experimental-mv
build wrapped-mv-noinline "$out/wrapped-noinline.c" -mmultivalue -Xclang -target-abi -Xclang experimental-mv
build abi-noinline "$out/abi-noinline.c"
build abi-mv-noinline "$out/abi-noinline.c" -mmultivalue -Xclang -target-abi -Xclang experimental-mv
build split-noinline "$out/split-noinline.c"
build locals-noinline "$out/locals-noinline.c"
echo "native x86-64: $("$out/native" "$FIB" "$MIX" | tr '\n' ' ')"
node tests/regsum/bench.mjs "$out" "$FIB" "$MIX"
