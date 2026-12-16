#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/a64fma/run.sh: rt/linux-a64/a64.h's FMAS and FMAD (FMLA, FMADD and the rest: one rounding, and Arm's NaNs)
# built for wasm, against the same built for this machine, on 2 million cases of each (FMAD only in the relaxed build) (cases.c: random bits,
# numbers near 1, subnormals, zeros, infinities, NaNs, sums that cancel or land on a halfway point). Twice when this
# Node's relaxed multiply-add is fused (probe.mjs): as built by default, and with -mrelaxed-simd
# -DA64_WASM_RELAXED_FMA, the build a page picks after that probe. Needs clang with its wasm32 target, wasm-ld and
# Node 22 or later (NODE names one); the relaxed build also clang 16 or later. N and SEED change the cases
set -uo pipefail
R=$(cd "$(dirname "$0")/../.." && pwd); T=$R/tests/a64fma; P=$R/tools/perf/a64; o=$(mktemp -d); trap 'rm -rf "$o"' EXIT
node=${NODE:-node}
clang -O2 -I"$R/rt" -w -o "$o/cases" "$T/cases.c" -lm && "$o/cases" "${N:-2000000}" "${SEED:-0x9e3779b97f4a7c15}" "$o/cases.bin" "$o/cases64.bin" || exit 1
W="--target=wasm32 -O2 -ffreestanding -nostdlib -I$P/winc -I$R/rt -w -Wl,--no-entry -Wl,--export=check -Wl,--export-if-defined=check64 -Wl,--export=buf
  -Wl,--export=first -Wl,--import-undefined"
clang $W -o "$o/default.wasm" "$T/check.c" "$P/wlibc.c" || exit 1
m="$o/default.wasm"
# (a clang without relaxed SIMD's multiply-add, before 16, builds the default alone)
if clang --target=wasm32 -O2 -msimd128 -mrelaxed-simd -nostdlib -Wl,--no-entry -Wl,--export=probe -o "$o/probe.wasm" "$T/probe.c" 2> /dev/null
then p=$("$node" "$T/probe.mjs" "$o/probe.wasm"); else p="not built: this clang has no __builtin_wasm_relaxed_madd_f32x4"; fi
if [ "$p" = fused ]; then
  clang $W -msimd128 -mrelaxed-simd -DA64_WASM_RELAXED_FMA -o "$o/relaxed.wasm" "$T/check.c" "$P/wlibc.c" || exit 1
  m="$m $o/relaxed.wasm"
fi
(cd "$o" && "$node" "$T/check.mjs" cases.bin cases64.bin ${m//$o\//}) > "$o/out.txt"; r=$?
sed "s|$o/||" "$o/out.txt" | grep -v '^[a-z]*\.wasm [a-z]* [0-9]* [0-9]*$'
[ $r = 0 ] || { echo "a64fma: lanes differ from this machine's fmaf:"; cat "$o/out.txt"; exit 1; }
s=$(awk '{ printf "%s%s %s %d of %d as this machine\047s", (NR > 1 ? ", " : ""), $1, $2, $3 - $4, $3 }' "$o/out.txt")
[ "$p" = fused ] || s="$s; relaxed not run (this Node's relaxed multiply-add: $p)"
echo "$s"
