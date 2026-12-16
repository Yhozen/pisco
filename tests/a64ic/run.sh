#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/a64ic/run.sh: the lifter's inline caches (LIFTER_A64_IC: a return address and the target the indirect branch
# after its call took). tools/aotjit/sitesprog.py's frame sends to 512 classes from 512 call sites, all through
# fixtures/a64bench's objc_msgSend and its one br; with each site's method in the file (and two sites given a wrong
# one, which must still run the right method), the lifted frame must give the checksum of the same C compiled
# straight to wasm and of the lift without the file, and run in under 0.6 of the lift without it
set -euo pipefail
R=$(cd "$(dirname "$0")/../.." && pwd); o=$(mktemp -d); trap 'rm -rf "$o"' EXIT
A="-target aarch64-linux-gnu -O2 -ffreestanding -fno-builtin -fno-stack-protector -fno-pic -mno-outline-atomics -march=armv8-a"
F=$R/fixtures/a64bench; P=$R/tools/perf/a64; L=${LIFTER:-$R/target/release/lifter}
python3 "$R/tools/aotjit/sitesprog.py" 512 > "$o/sites.c"
clang $A -c "$o/sites.c" -o "$o/sites.o"; clang $A -c "$F/msgsend.S" -o "$o/msgsend.o"
ld.lld -static -e _start -o "$o/sites.a64" "$o/sites.o" "$o/msgsend.o"
sym() { llvm-nm "$o/sites.a64" | awk -v s="$1" '$3 == s { sub(/^0+/, "", $1); print $1 }'; }
msg=$(sym msg); send=$(sym objc_msgSend)
# the stub's br x16 and objc_msgSend's br x17, and the methods m0 to m511 in order
llvm-objdump -d --no-show-raw-insn "$o/sites.a64" > "$o/dis"
b16=$(awk '$2 == "br" && $3 == "x16" { sub(":", "", $1); print $1 }' "$o/dis"); b17=$(awk '$2 == "br" && $3 == "x17" { sub(":", "", $1); print $1 }' "$o/dis")
for i in $(seq 0 511); do sym m$i; done > "$o/methods"
{ echo "$b16 $send"; echo "$b17 $(tr '\n' ' ' < "$o/methods")"; } > "$o/targets"
# each call to msg in frame, in order: its return address and the method its class has; sites 7 and 300 get m8 and m0
awk -v m="0x$msg" '$2 == "bl" && $3 == m { sub(":", "", $1); print $1 }' "$o/dis" > "$o/calls"
[ "$(wc -l < "$o/calls")" = 512 ] || { echo "a64ic: expected 512 calls to msg, found $(wc -l < "$o/calls")"; exit 1; }
m0=$(sed -n 1p "$o/methods"); m8=$(sed -n 9p "$o/methods"); n=0
paste -d' ' "$o/calls" "$o/methods" | while read -r c m; do n=$((n + 1)); [ $n = 8 ] && m=$m8; [ $n = 301 ] && m=$m0; printf '%x %s\n' $((0x$c + 4)) "$m"; done > "$o/icmap"
W="--target=wasm32 -O2 -flto -ffreestanding -nostdlib -I$P/winc -w -Wl,--no-entry -Wl,--export=run -Wl,--export=setup
  -Wl,--import-undefined -Wl,-z,stack-size=1048576 -Wl,--initial-memory=$((300 << 20)) -mllvm -disable-machine-licm -mllvm -vectorize-slp=false"
sed 's/static void setup(void)/static void s_setup(void)/; s/{ setup(); return/{ s_setup(); return/' "$o/sites.c" > "$o/direct-sites.c"
clang $W -o "$o/direct.wasm" "$F/direct.c" "$o/direct-sites.c" "$P/wlibc.c"
for v in plain ic; do
  mkdir "$o/$v"; ic=; [ $v = ic ] && ic="$o/icmap"
  LIFTER_A64_JIT=1 LIFTER_A64_NORET=1 LIFTER_A64_LOCALS=1 LIFTER_A64_TARGETS="$o/targets" LIFTER_A64_IC=$ic "$L" "$o/sites.a64" "$o/$v/s.c" > /dev/null 2>&1
  clang $W -I"$R/rt" -I"$o/$v" -o "$o/$v.wasm" "$P/aotrt.c" "$P/wlibc.c" "$o/$v"/s*.c
done
cat > "$o/run.mjs" <<'JS'
import { readFileSync } from 'fs';
const out = [];
for (const f of process.argv.slice(2)) {
  const i = await WebAssembly.instantiate(new WebAssembly.Module(readFileSync(f)), { env: { trap: pc => { throw new Error(f + ': trap at ' + pc.toString(16)); }, now: () => performance.now(), a_jit: pc => { throw new Error(f + ': a_jit at ' + pc.toString(16)); } } });
  i.exports.setup(); const c = i.exports.run(1n), t = [];
  for (let r = 0; r < 31; r++) { const t0 = performance.now(); if (i.exports.run(1n) !== c) throw new Error(f + ': checksum changed'); t.push(performance.now() - t0); }
  t.sort((a, b) => a - b); out.push(c + ' ' + t[15].toFixed(2));
}
console.log(out.join('\n'));
JS
node "$o/run.mjs" "$o/direct.wasm" "$o/plain.wasm" "$o/ic.wasm" > "$o/res"
read -r cd td < <(sed -n 1p "$o/res"); read -r cp tp < <(sed -n 2p "$o/res"); read -r ci ti < <(sed -n 3p "$o/res")
[ "$cd" = "$cp" ] && [ "$cd" = "$ci" ] || { cat "$o/res"; echo "a64ic: checksums differ: C $cd, lifted $cp, with inline caches $ci"; exit 1; }
awk -v a="$ti" -v b="$tp" 'BEGIN { exit !(a < 0.6 * b) }' || { echo "a64ic: the frame with inline caches ran $ti ms, without $tp ms (C: $td ms)"; exit 1; }
echo "sends to 512 classes from 512 sites, each through objc_msgSend's one br: $ti ms a frame with inline caches (two of them wrong), $tp ms without, $td ms in C compiled straight to wasm; the same checksum"
