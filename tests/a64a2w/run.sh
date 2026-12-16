#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/a64a2w/run.sh: tools/aotjit/a2w.py, the stand-in JIT that tools/aotjit/vsjit.sh measures pisco against.
# fixtures/a64bench built for aarch64 Linux and translated to wasm twice (the registers in locals, and in memory:
# MEMREGS=1), each run in Node beside the same C compiled straight to wasm: the integer workloads' checksums (all but
# float, whose NEON arithmetic a2w.py does not translate) must agree (tools/perf/a64/ab.mjs). Then fixtures/a64a2w,
# forms it once translated wrongly (ldp onto its own base, mov from a vector's lane, movi with msl), both ways: work(k)
# must be what the fixture says. About 15 s. Needs
# clang with its AArch64 and wasm32 targets, ld.lld, wasm-ld, Node 22 or later (NODE) and python3 with capstone
set -uo pipefail
R=$(cd "$(dirname "$0")/../.." && pwd); P=$R/tools/perf/a64; F=$R/fixtures/a64bench; o=$(mktemp -d); trap 'rm -rf "$o"' EXIT
A="-target aarch64-linux-gnu -O2 -ffreestanding -fno-builtin -fno-stack-protector -fno-pic -mno-outline-atomics -march=armv8-a"
clang $A -c "$F/bench.c" -o "$o/bench.o" && clang $A -c "$F/msgsend.S" -o "$o/msgsend.o" &&
  ld.lld -static -e _start -o "$o/bench.a64" "$o/bench.o" "$o/msgsend.o" || exit 1
W="--target=wasm32 -O2 -ffreestanding -nostdlib -I$P/winc -w -Wl,--no-entry -Wl,--export=run -Wl,--export=setup
  -Wl,--import-undefined -Wl,-z,stack-size=1048576 -Wl,--initial-memory=$((300 << 20))"
clang $W -o "$o/direct.wasm" "$F/direct.c" "$F/bench.c" "$P/wlibc.c" || exit 1
python3 "$R/tools/aotjit/a2w.py" "$o/bench.a64" "$o/locals.wasm" 2> "$o/a2w.txt" &&
  MEMREGS=1 python3 "$R/tools/aotjit/a2w.py" "$o/bench.a64" "$o/memregs.wasm" 2>> "$o/a2w.txt" || { cat "$o/a2w.txt"; exit 1; }
cd "$o" && KS="0 1 2 4 5 6" "${NODE:-node}" "$P/ab.mjs" 1 direct.wasm locals.wasm memregs.wasm > ab.txt 2>&1 ||
  { echo "a64a2w: the translated workloads' checksums are not the straight C's:"; cat ab.txt; exit 1; }
clang $A -c "$R/fixtures/a64a2w/cases.S" -o "$o/cases.o" && ld.lld -static -e work -o "$o/cases.a64" "$o/cases.o" || exit 1
cat > "$o/cases.mjs" <<'JS'
import { readFileSync } from 'fs';
const m = await WebAssembly.compile(readFileSync(process.argv[2]));
for (const k of process.argv.slice(3)) {
  const i = await WebAssembly.instantiate(m, { env: { trap: pc => { throw new Error('trap ' + pc.toString(16)); }, now: () => performance.now() } });
  i.exports.setup(); console.log(k, BigInt.asUintN(64, i.exports.run(BigInt(k))).toString(16).padStart(16, '0'));
}
JS
want="0 0000000000000012
1 0000000000000007
2 000012ff000012ff"
for v in locals memregs; do
  mr=; [ $v = memregs ] && mr=1
  MEMREGS=$mr python3 "$R/tools/aotjit/a2w.py" "$o/cases.a64" "$o/cases-$v.wasm" 2> "$o/a2w.txt" || { cat "$o/a2w.txt"; exit 1; }
  got=$("${NODE:-node}" "$o/cases.mjs" "$o/cases-$v.wasm" 0 1 2 2>&1)
  [ "$got" = "$want" ] || { echo "a64a2w: fixtures/a64a2w translated by a2w.py ($v) is not the fixture's work(k) (k, result):"; paste <(echo "$want") <(echo "$got"); exit 1; }
done
echo "6 integer workloads translated by a2w.py, registers in locals and in memory, as the straight C's; fixtures/a64a2w's three forms as the fixture says: $(awk 'NR > 1 { printf "%s %s ms, ", $1, $3 }' ab.txt | sed 's/, $//')"
