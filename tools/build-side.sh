#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# build-side.sh <elf> <name> <out.wasm> [<hex address>...]: a program of a machine (rt/microvm-x64) as a module of its own (a wasm side
# module, web/side.mjs): lifted (lifter --user <name>), compiled position-independent with the flags of a machine's
# app, linked by wasm-ld -shared. web/lift.mjs runs it for a program met when it first runs.
# Environment: WASI_SDK (default ~/tools/wasi-sdk-34.0-x86_64-linux), JOBS, OPT (default -O2), SPLIT (default 4),
# PISCO_PROFILE=1 (a training run's module: each function says once that it ran, rt/cpu.h PROF_FN), LIFT_ONLY=1
# (only the functions the addresses name and what they call: a part of the program, web/lift.mjs).
# The addresses: function starts the lifter is told of (a program's dynamic symbols' functions, web/lift.mjs); @<file>
# for a file of them.
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd); elf=$1; name=$2; out=$3; shift 3
entries=(); for a in "$@"; do case $a in @*) entries+=(--entries "${a#@}") ;; *) entries+=(--entry "$a") ;; esac; done
W=${WASI_SDK:-$HOME/tools/wasi-sdk-34.0-x86_64-linux}/bin; JOBS=${JOBS:-$(nproc)}
d=$(mktemp -d "${TMPDIR:-/tmp}/pisco-side.XXXXXX"); trap 'rm -rf "$d"' EXIT
"$root/target/release/lifter" "$elf" "$d/app.c" --split "${SPLIT:-4}" --user "$name" ${LIFT_ONLY:+--only} "${entries[@]}" > "$d/lifter.log" 2>&1 || { cat "$d/lifter.log" >&2; exit 1; }
CF="--target=wasm32-wasip1-threads -matomics -mbulk-memory -msimd128 -mnontrapping-fptoint -msign-ext -mllvm -wasm-enable-sjlj ${OPT:--O2} -fno-strict-aliasing -I$root/rt -Wno-everything -DGUEST_BITS=64 -DGUEST_MACHINE=1 -DGUEST_LINUX=1 -mtail-call -fPIC -ffreestanding${PISCO_PROFILE:+ -DPISCO_PROFILE=1}"
CF="$CF -mllvm -memdep-block-scan-limit=2000 -mllvm -memdep-block-number-limit=5000 -mllvm -dse-memoryssa-scanlimit=2000 -mllvm -dse-memoryssa-walklimit=1000 -mllvm -dse-memoryssa-defs-per-block-limit=50000 -mllvm -earlycse-mssa-optimization-cap=5000"   # (as tools/build-app.sh: the memory analysis looks further)
# each part's object kept by its text, the flags and the runtime's headers (PISCO_LIFT_CACHE/obj, or none): a lift
# again with a function more compiles only the parts that changed (the lifter puts each function in the part its
# address says)
OBJ=${PISCO_OBJ_CACHE:-}; [ -z "$OBJ" ] || mkdir -p "$OBJ"
HK=$( { printf '%s' "$CF"; cat "$root"/rt/*.h; } | sha256sum | cut -c1-12)
cc() { # a part
  local f=$1 k=""
  if [ -n "$OBJ" ]; then k=$(cat "$f" | sha256sum | cut -c1-40)-$HK; [ -f "$OBJ/$k.o" ] && { cp "$OBJ/$k.o" "$f.o"; return; }; fi
  "$W/clang" $CF -c "$f" -o "$f.o" && { [ -z "$k" ] || { cp "$f.o" "$OBJ/$k.o.$$.part" && mv "$OBJ/$k.o.$$.part" "$OBJ/$k.o"; }; }
}
export -f cc; export W CF OBJ HK
ls "$d"/app*.c | xargs -P "$JOBS" -I{} bash -c 'cc "{}"'
for f in "$d"/app*.c; do [ -f "$f.o" ] || { echo "build-side.sh: $f did not compile" >&2; exit 1; }; done
"$W/wasm-ld" -shared --experimental-pic --shared-memory --export="${name}_program" --unresolved-symbols=import-dynamic -o "$out.$$.part" "$d"/app*.c.o
mv "$out.$$.part" "$out"
