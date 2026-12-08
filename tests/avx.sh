#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/avx.sh: the VEX instructions, and SSE4.1 (fixtures/sse41), (crates/lifter/src/avx.rs, rt/avx.h) against a real CPU. fixtures/avx, built for
# Zen 2, is lifted with the exact fused multiply-add (PISCO_FMA_EXACT) and run in Node; what it prints must be
# fixtures/avx/expected.txt, what it printed natively. Then, when this machine has AVX2, FMA and BMI2, the native
# run again, against the same file. Needs musl (tools/setup-toolchain.sh musl).
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd); cd "$root"
out=out/avx; rm -rf "$out"; mkdir -p "$out"
fixtures/avx/build.sh "$out" > /dev/null
OPT='-O2 -DPISCO_FMA_EXACT=1' tools/build-app.sh "$out/avx" "$out" > "$out/build.log" 2>&1 || { tail "$out/build.log"; exit 1; }
grep -q 'not lifted yet, in the other functions: 0 instructions' "$out/build.log" || { grep -B2 -A40 'not lifted' "$out/build.log" | head -60; echo "avx: instructions the lifter does not know"; exit 1; }
node web/run-node.mjs "$out/app.wasm" "$out/avx" > "$out/lifted.txt"
diff fixtures/avx/expected.txt "$out/lifted.txt" || { echo "avx: the lifted results differ from the CPU's"; exit 1; }
if grep -q avx2 /proc/cpuinfo && grep -q ' fma' /proc/cpuinfo && grep -q bmi2 /proc/cpuinfo; then
  "$out/avx" | diff fixtures/avx/expected.txt - || { echo "avx: this CPU prints something else"; exit 1; }
fi
echo "avx: $(tail -1 "$out/lifted.txt"), the same lifted as on the CPU"
# fixtures/sse41: SSE4.1's rounding, blends, dot products, insertps/extractps, the memory forms of pextrw/b/d/q, pmuldq and phminposuw, and movbe (Android's x86-64
# libraries use them, docs/android.md), the same way
s=out/sse41; rm -rf "$s"; mkdir -p "$s"
fixtures/sse41/build.sh "$s" > /dev/null
tools/build-app.sh "$s/sse41" "$s" > "$s/build.log" 2>&1 || { tail "$s/build.log"; exit 1; }
grep -q 'not lifted yet, in the other functions: 0 instructions' "$s/build.log" || { grep -A40 'not lifted' "$s/build.log" | head -40; echo "sse41: instructions the lifter does not know"; exit 1; }
node web/run-node.mjs "$s/app.wasm" "$s/sse41" | diff fixtures/sse41/expected.txt - || { echo "sse41: the lifted results differ from the CPU's"; exit 1; }
if grep -q sse4_1 /proc/cpuinfo && grep -q movbe /proc/cpuinfo; then "$s/sse41" | diff fixtures/sse41/expected.txt - || { echo "sse41: this CPU prints something else"; exit 1; }; fi
echo "sse41: $(wc -l < fixtures/sse41/expected.txt) results, the same lifted as on the CPU"
