#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/memcost/run.sh: what a software page table and dirty marks on stores would cost the lifted code
# (docs/research/memory-costs.md). Builds fixtures/bench with the real runtime, then the same lifted C with each
# variant of tests/memcost/cpu-patch.h, and times them in Node. Run from the repository root after tests/run.sh build.
# Environment: RUNS (default 5), WASI_SDK.
set -euo pipefail
exe=fixtures/bench/target/x86_64-pc-windows-msvc/release/bench.exe; out=out/memcost; RUNS=${RUNS:-5}; here=tests/memcost
W=${WASI_SDK:-$HOME/tools/wasi-sdk-34.0-x86_64-linux}/bin
mkdir -p "$out/inc"
SPLIT=1 tools/build-title.sh "$exe" "$out/title" > "$out/title.log" 2>&1
# rt/cpu.h with its guest-memory macros replaced by cpu-patch.h's
python3 - "$out/inc/cpu.h" <<'PY'
import re, sys
s = open('rt/cpu.h').read()
a, b = s.index('#define GP(a)'), s.index('\n', s.index('#define MV(a)')) + 1
s = s[:a] + '#include "cpu-patch.h"\n' + s[b:]
s = s.replace('#define PUSH64(v) do { R[RSP] -= 8; M64(R[RSP]) = (v); } while (0)', '#define PUSH64(v) do { R[RSP] -= 8; PUSHM64(R[RSP]) = (v); } while (0)')
assert 'PUSHM64(R[RSP])' in s
open(sys.argv[1], 'w').write(s)
PY
cp "$here/cpu-patch.h" "$out/inc/"
python3 "$here/instrument.py" "$out/title/title.c" "$out/stores.c"
python3 "$here/instrument.py" "$out/title/title.c" "$out/stores-nostack.c" --skip-stack
TG="--target=wasm32-wasip1-threads -matomics -mbulk-memory -msimd128 -mnontrapping-fptoint -msign-ext"
CF="$TG -mllvm -wasm-enable-sjlj -O2 -fno-strict-aliasing -I$out/inc -Irt -Wno-everything -DGUEST_BITS=64"
"$W/clang" $TG -O2 -c "$here/tables.c" -o "$out/tables.o"
objs="$(ls "$out"/title/rt_*.o) $out/title/imports.gen.o $out/title/recipe.gen.o $out/tables.o"
build() { # name, lifted file, flags
  "$W/clang" $CF -ffreestanding ${@:3} -c "$2" -o "$out/$1.o"
  "$W/clang" $TG -pthread "$out/$1.o" $objs -Wno-unused-command-line-argument -o "$out/$1.wasm" -mllvm -wasm-enable-sjlj -lsetjmp \
    -Wl,--import-memory,--shared-memory,--initial-memory=67108864,--max-memory=4294967296 \
    -Wl,--export=wasi_thread_start,--export=rt_last_pc,--stack-first,-z,stack-size=8388608,--export=__heap_base; }
build today "$out/title/title.c"
build table-64k "$out/title/title.c" -DMC_TABLE=16
build table-4k "$out/title/title.c" -DMC_TABLE=12
build table-4k-checked "$out/title/title.c" -DMC_TABLE=12 -DMC_CROSS
build dirty-64k "$out/stores.c" -DMC_DIRTY=16
build dirty-4k "$out/stores.c" -DMC_DIRTY=12
build dirty-4k-cond "$out/stores.c" -DMC_DIRTY=12 -DMC_COND
build dirty-4k-nostack "$out/stores-nostack.c" -DMC_DIRTY=12 -DMC_NOPUSH
build table-and-dirty-4k "$out/stores.c" -DMC_TABLE=12 -DMC_CROSS -DMC_DIRTY=12
fixtures/bench-native/target/release/bench-native > "$out/native.txt"; cat "$out/native.txt"
mods=$(echo "$out"/{today,table-64k,table-4k,table-4k-checked,dirty-64k,dirty-4k,dirty-4k-cond,dirty-4k-nostack,table-and-dirty-4k}.wasm)
# each workload's loop is entered once, so by default it runs in V8's baseline code; the second table is the optimising compiler's
node "$here/times.mjs" "$exe" "$RUNS" "$out/native.txt" $mods
NODE_FLAGS=--no-liftoff node "$here/times.mjs" "$exe" "$RUNS" "$out/native.txt" $mods
