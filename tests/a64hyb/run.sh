#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/a64hyb/run.sh: tools/aotjit/hybrid.sh's mix of a2w.py's code and pisco's lifted code in one wasm process
# gives fixtures/a64bench's checksums, with four hot sets: the message send alone (msg and objc_msgSend: the JIT
# calls into lifted code that branches back out to the JIT's methods), some methods (the JIT's loops and send call
# them), the loops alone (objc's and virt's chunks: lifted code calls the JIT's send and methods and goes on where
# they return), and every chunk but _start's (the JIT runs only the entry). One round each, the workloads
# that cross (fib, objc, virt); hybrid.sh fails when a mix's checksum is not the JIT's and the lifted code's
set -euo pipefail
R=$(cd "$(dirname "$0")/../.." && pwd); o=$(mktemp -d); trap 'rm -rf "$o"' EXIT
A="-target aarch64-linux-gnu -O2 -ffreestanding -fno-builtin -fno-stack-protector -fno-pic -mno-outline-atomics -march=armv8-a"
F=$R/fixtures/a64bench
clang $A -c "$F/bench.c" -o "$o/bench.o"; clang $A -c "$F/msgsend.S" -o "$o/msgsend.o"
ld.lld -static -e _start -o "$o/bench.a64" "$o/bench.o" "$o/msgsend.o"
sym() { llvm-nm "$o/bench.a64" | awk -v s="$1" '$3 == s { sub(/^0+/, "", $1); print $1 }'; }
for s in msg objc_msgSend; do sym $s; done > "$o/send.txt"
for s in m_add m_get r_area t_grow; do sym $s; done > "$o/methods.txt"
for s in objc virt; do sym $s; done > "$o/loops.txt"
llvm-nm "$o/bench.a64" | awk '$2 ~ /[tT]/ && $3 != "_start" { sub(/^0+/, "", $1); print $1 }' > "$o/most.txt"
for h in send methods loops most; do
  [ "$(wc -l < "$o/$h.txt")" -ge 2 ] || { echo "a64hyb: no symbols for the $h set"; exit 1; }
  HOT="$o/$h.txt" KS="0 5 6" OUT="$o/$h" "$R/tools/aotjit/hybrid.sh" 1 > "$o/$h.out" || { cat "$o/$h.out"; echo "a64hyb: $h: checksums differ"; exit 1; }
  grep -q 'virt.*same' "$o/$h.out" || { cat "$o/$h.out"; exit 1; }
done
echo "4 hot sets (the send, some methods, the loops, nearly all) lifted by pisco and mixed with a2w.py's code in one wasm process: the checksums are the JIT's and pisco's"
