#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tools/aotjit/compilecost.sh [functions]: what lifting a framework's worth of code costs, and what loading it costs
# once compiled. tools/aotjit/bigprog.py's program (default 2,000 functions) built for aarch64 Linux, then: lifted by
# pisco; each file compiled by clang (-O2, or OPT) on every core, and linked; translated by tools/aotjit/a2w.py, the
# stand-in JIT. Prints the time of each step, the CPU time clang took, and how long V8 takes to compile each module:
# lazily (Node's default), with Liftoff alone and with TurboFan alone, all functions at once. RUN=1 also times work(1)
# in each (tools/perf/a64/ab.mjs). OUT keeps the files. Needs clang with its AArch64 and wasm32 targets, ld.lld, Node
# 22 or later (NODE), the built lifter (LIFTER) and python3 with capstone
set -euo pipefail
R=$(cd "$(dirname "$0")/../.." && pwd); T=$R/tools/aotjit; P=$R/tools/perf/a64; F=$R/fixtures/a64bench
L=${LIFTER:-$R/target/release/lifter}; N=${NODE:-node}; O=${OPT:--O2}
o=${OUT:-$(mktemp -d)}; mkdir -p "$o"; cd "$o"
t() { local s; s=$(date +%s%N); "$@"; echo $(( ($(date +%s%N) - s) / 1000000 )); }
python3 "$T/bigprog.py" "${1:-2000}" > big.c
A="-target aarch64-linux-gnu -O2 -ffreestanding -fno-builtin -fno-stack-protector -fno-pic -mno-outline-atomics -march=armv8-a"
clang $A -c big.c -o big.o; clang $A -c "$F/msgsend.S" -o msgsend.o; ld.lld -static -e _start -o big.a64 big.o msgsend.o
ins=$(llvm-objdump -d --no-show-raw-insn big.a64 | grep -c '^ *[0-9a-f]*:' || true)
echo "big.a64: $ins instructions"
rm -rf lift; mkdir lift; echo "lift: $(t sh -c "\"$L\" big.a64 lift/big.c > /dev/null 2>&1") ms, $(ls lift/*.c | wc -l) files, $(cat lift/*.c | wc -c) bytes of C"
cp "$P/aotrt.c" "$P/wlibc.c" lift/
W="--target=wasm32 $O -ffreestanding -nostdlib -I$P/winc -w -msimd128 -mbulk-memory -I$R/rt -Ilift"
read -r ms cpu < <(python3 - "$W" lift << 'PY'
import concurrent.futures as cf, glob, os, resource, shlex, subprocess, sys, time
w = shlex.split(sys.argv[1]); fs = sorted(glob.glob(sys.argv[2] + '/*.c')); t = time.time()
with cf.ThreadPoolExecutor(os.cpu_count()) as ex:
    list(ex.map(lambda f: subprocess.run(['clang', *w, '-c', f, '-o', f[:-2] + '.o'], check=True), fs))
u = resource.getrusage(resource.RUSAGE_CHILDREN); print(round((time.time() - t) * 1000), round(u.ru_utime + u.ru_stime, 1))
PY
)
echo "clang $O: $ms ms on $(nproc) cores, $cpu CPU-s"
echo "link: $(t clang --target=wasm32 -nostdlib -Wl,--no-entry -Wl,--export=run -Wl,--export=setup -Wl,--import-undefined \
  -Wl,-z,stack-size=1048576 -Wl,--initial-memory=$((300 << 20)) -o pisco.wasm lift/*.o) ms"
echo "a2w.py: $(t python3 "$T/a2w.py" big.a64 jit.wasm 2> /dev/null) ms"
cat > v8c.mjs << 'J'
import { readFileSync } from 'fs';
const b = readFileSync(process.argv[2]); const t0 = performance.now(); await WebAssembly.compile(b);
console.log((performance.now() - t0).toFixed(0));
J
for m in pisco.wasm jit.wasm; do
  echo "$m: $(($(stat -c %s $m) / 1000)) KB; V8 compile lazy $("$N" v8c.mjs $m) ms," \
    "Liftoff $("$N" --no-wasm-lazy-compilation --liftoff-only v8c.mjs $m) ms," \
    "TurboFan $("$N" --no-wasm-lazy-compilation --no-liftoff v8c.mjs $m) ms," \
    "TurboFan on one thread $("$N" --no-wasm-lazy-compilation --no-liftoff --single-threaded v8c.mjs $m) ms"
done
[ -n "${RUN:-}" ] && KS=1 "$N" "$P/ab.mjs" 5 pisco.wasm jit.wasm | sed 's/^fnv   /work(1)/' || true
