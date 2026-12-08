#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 Gabriel Perez <gabriel@garox.org>
# The demo's guest programs, built from source for each ISA with zig cc
# (static, musl): isa (this folder) and CoreMark (eembc/coremark, Apache-2.0,
# fetched at a pinned commit). Output: $OUT/<isa>/{isa,coremark}.
#   OUT=dir COREMARK_SRC=dir tools/multiisa/guest/build.sh
set -eu
here=$(cd "$(dirname "$0")" && pwd)
OUT=${OUT:-$here/../../../out/multiisa/guest}
COREMARK_SRC=${COREMARK_SRC:-$OUT/src/coremark}
COREMARK_COMMIT=1f483d5b8316753a742cbf5590caf5bd0a4e4777
ZIG=${ZIG:-zig}
if [ ! -f "$COREMARK_SRC/core_main.c" ]; then
	mkdir -p "$(dirname "$COREMARK_SRC")"
	git clone -q https://github.com/eembc/coremark "$COREMARK_SRC"
	git -C "$COREMARK_SRC" checkout -q --detach "$COREMARK_COMMIT"
fi
# CoreMark takes its iteration count from argv (seed1 seed2 seed3 iterations:
# coremark 0x0 0x0 0x66 3000); without it, it runs at least 10 s (a valid run).
# i386: static ELF32 programs, which the guest kernel runs on kwemu's x86 front end in
# 32-bit mode (unkernel arch/wasm/kernel/x86_32.c: loader + int 0x80 table, no CONFIG_COMPAT).
for t in x86_64 x86 aarch64 riscv64; do
	case $t in
	x86_64) isa=x86_64; cpu=x86_64 ;;
	x86) isa=i386; cpu=i686 ;;
	aarch64) isa=aarch64; cpu=generic ;;
	riscv64) isa=riscv64; cpu=baseline_rv64 ;;
	esac
	mkdir -p "$OUT/$isa"
	$ZIG cc -target $t-linux-musl -mcpu=$cpu -O2 -static -s -o "$OUT/$isa/isa" "$here/isa.c"
	(cd "$COREMARK_SRC" && $ZIG cc -target $t-linux-musl -mcpu=$cpu -O2 -static -s \
		-Iposix -I. -DPERFORMANCE_RUN=1 -DFLAGS_STR="\"-O2 zig-cc $t\"" \
		-DUSE_CLOCK=0 -DUSE_PTHREAD=0 \
		core_list_join.c core_main.c core_matrix.c core_state.c core_util.c posix/core_portme.c \
		-o "$OUT/$isa/coremark")
	echo "$isa: $(file -b "$OUT/$isa/coremark" | cut -d, -f1-2)"
	# the same build with its symbols, for rv2c (riscv64 → C → wasm), which wants function symbols
	[ $isa = riscv64 ] && (cd "$COREMARK_SRC" && $ZIG cc -target $t-linux-musl -mcpu=$cpu -O2 -static \
		-Iposix -I. -DPERFORMANCE_RUN=1 -DFLAGS_STR="\"-O2 zig-cc $t\"" \
		-DUSE_CLOCK=0 -DUSE_PTHREAD=0 \
		core_list_join.c core_main.c core_matrix.c core_state.c core_util.c posix/core_portme.c \
		-o "$OUT/$isa/coremark.sym")
done
