#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tools/aotjit/shared.sh [runs [tierat]]: a framework's lifted code kept for the next program. iOS maps its frameworks
# (the dyld shared cache) at the same addresses in every app of one boot, so what one app's tier-up lifted of a
# framework's code is right for the next app too. Two programs of fixtures/a64shared, a and b, link
# tools/aotjit/bigprog.py's functions (BIG, default 1,500) as a framework at the same addresses (its own sections, at
# 8 MB and 12 MB, the program's own after them); live.mjs runs a with SHARED (the framework's hot chunks lifted into a module of their own, kept in a
# directory by a hash of the framework's bytes), then b without it and with it: b loads a's module before its first
# run, and its own tier-up lifts what is left. Fails when b's checksums with a's module are not those without it, or
# when b did not load it. Prints each start's runs, and a line: b's first run and the median of its runs before the
# tier-up, with and without a's module. FW=mega: fixtures/a64mega's message sends as the framework, and the
# programs c and d (each frame's time in the framework). OUT keeps the files; needs what tools/aotjit/live.sh does
set -euo pipefail
R=$(cd "$(dirname "$0")/../.." && pwd); T=$R/tools/aotjit; S=$R/fixtures/a64shared
L=${LIFTER:-$R/target/release/lifter}; export LIFTER=$L
o=${OUT:-$(mktemp -d)}; mkdir -p "$o"; cd "$o"; rm -rf shared
args=("$@")
A="-target aarch64-linux-gnu -O2 -ffreestanding -fno-builtin -fno-stack-protector -fno-pic -mno-outline-atomics -march=armv8-a"
# FW=mega: fixtures/a64mega's sends (and its objc_msgSend, fixtures/a64bench's) as the framework, and the programs c and d
rn=(--rename-section .text=.fwtext --rename-section .data=.fwdata --rename-section .bss=.fwbss --rename-section .rodata=.fwrodata)
case ${FW:-big} in
  big) python3 "$T/bigprog.py" "${BIG:-1500}" lib > lib.c; clang $A -c lib.c -o lib.o; llvm-objcopy "${rn[@]}" lib.o fw.o
    clang $A -c "$R/fixtures/a64bench/msgsend.S" -o msgsend.o; ps=(a b) ;;
  mega) clang $A -c "$R/fixtures/a64mega/mega.c" -o mega.o; llvm-objcopy --redefine-sym work=mega_work "${rn[@]}" mega.o fw1.o
    sed '/\.globl _start/,$d' "$R/fixtures/a64bench/msgsend.S" > fwmsg.S; clang $A -c fwmsg.S -o fwmsg.o
    llvm-objcopy "${rn[@]}" fwmsg.o fw2.o; ld.lld -r -o fw.o fw1.o fw2.o
    sed -n '/\.globl _start/,$p' "$R/fixtures/a64bench/msgsend.S" | sed '1i\	.text' > start.S; clang $A -c start.S -o msgsend.o; ps=(c d) ;;
  *) echo "shared.sh: FW is big or mega" >&2; exit 2 ;;
esac
# the framework's code at 8 MB and its data at 12 MB in each program, the program's own after them (a2w.py takes one
# segment of code)
printf '%s\n' 'SECTIONS { . = 0x800000; .fwtext : { *(.fwtext) } .text : { *(.text*) } .rodata : { *(.rodata*) }' \
  '. = 0xc00000; .fwdata : { *(.fwdata) } .fwrodata : { *(.fwrodata) } .fwbss : { *(.fwbss) } .data : { *(.data*) } .bss : { *(.bss*) } }' > fw.ld
for p in ${ps[@]}; do
  mkdir -p $p; clang $A -c "$S/$p.c" -o $p/$p.o
  ld.lld -static -e _start -T fw.ld -o $p/$p.a64 $p/$p.o msgsend.o fw.o
  rm -rf $p/full; mkdir $p/full; "$L" $p/$p.a64 $p/full/l.c > /dev/null 2>&1
  grep -ho '^u64 c_[0-9a-f]*' $p/full/l*.c | sed 's/u64 c_//' | sort > $p/chunks.txt
  LIVE=1 python3 "$T/a2w.py" $p/$p.a64 $p/jit.wasm 2> /dev/null
done
# the framework's range: its code, the same in both
set -- $(llvm-readelf -S ${ps[0]}/${ps[0]}.a64 | sed -n 's/.* \.fwtext  *PROGBITS  *\([0-9a-f]*\) [0-9a-f]* \([0-9a-f]*\) .*/\1 \2/p'); at=$(printf '%x-%x' $((0x$1)) $((0x$1 + 0x$2))); set -- "${args[@]}"
run() { "${NODE:-node}" "$T/live.mjs" $1/$1.a64 $1/jit.wasm $1/chunks.txt 0 "${2:-12}" "${3:-10}"; }
export MIN=${MIN:-100} RETIER=${RETIER:-0}; ta=${2:-10}
a=${ps[0]} b=${ps[1]}
echo "$a, with nothing shared yet:"; SHARED=$o/shared SHARED_AT=$at run $a "$@" | sed 's/^/  /' | tee a.out
echo "$b, on its own:"; run $b "$@" | sed 's/^/  /' | tee b0.out
echo "$b, with what $a lifted of the framework:"; SHARED=$o/shared SHARED_AT=$at run $b "$@" | sed 's/^/  /' | tee b1.out
s0=$(sed -n 's/^  run 1: [0-9.]* ms //p' b0.out); s1=$(sed -n 's/^  run 1: [0-9.]* ms //p' b1.out)
[ "${s1%% *}" = "${s0%% *}" ] || { echo "shared.sh: $b's checksum with $a's module is ${s1%% *}, ${s0%% *} without it"; exit 1; }
grep -q '^  shared: ' b1.out || { echo "shared.sh: $b did not load $a's module"; exit 1; }
f() { sed -n 's/^  run 1: \([0-9.]*\) ms.*/\1/p' $1; }
m() { sed -n 's/^  run \([0-9]*\): \([0-9.]*\) ms.*/\1 \2/p' $1 | awk -v t="$ta" '$1 > 1 && $1 <= t { print $2 }' | sort -n | awk '{ a[NR] = $1 } END { print a[int((NR + 1) / 2)] }'; }
echo "shared: $b's first run $(f b1.out) ms with $a's module, $(f b0.out) ms without; its runs before its own tier-up $(m b1.out) ms, $(m b0.out) ms"
