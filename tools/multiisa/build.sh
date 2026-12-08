#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 Gabriel Perez <gabriel@garox.org>
# Build the whole multi-ISA demo into WORK (README.md in this folder):
#   tools/multiisa/build.sh WORK [step...]
# Steps (default: all, in order): unkernel guest doom aot rv64 a64 initrd snapshot results site
# Needs: git, clang/lld (LLVM >= 22), zig 0.16, node >= 24, cmake, ninja, bc,
# zstd, e2fsprogs, python3, curl (unkernel's setup.sh checks its own), cargo
# and wasi-sdk 34 for the aot step, qemu-user for the results step, and
# google-chrome for the Chrome rows and the page runner.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
pisco=$(cd "$here/../.." && pwd)
WORK=$(mkdir -p "$1" && cd "$1" && pwd); shift
steps=${*:-unkernel guest doom aot rv64 a64 initrd snapshot results site}
UNKERNEL_REPO=https://github.com/Yhozen/unkernel
UNKERNEL_BASE=4cffbba   # main: PR #2 (x86 program starts) merged, 2026-12-06
uk=$WORK/unkernel
for step in $steps; do
	echo "== $step"
	case $step in
	unkernel)
		if [ ! -d "$uk/.git" ]; then
			git clone -q "$UNKERNEL_REPO" "$uk"
			git -C "$uk" checkout -q -b multi-isa "$UNKERNEL_BASE"
			git -C "$uk" -c user.name=multiisa -c user.email=multiisa@localhost am -q "$here"/unkernel-patches/*.patch
		fi
		(cd "$uk" && ./setup.sh && kernel/build.sh toolchain && kernel/build.sh kernel && kernel/build.sh base)
		;;
	guest)
		OUT=$WORK/guest COREMARK_SRC=$WORK/src/coremark sh "$here/guest/build.sh"
		OUT=$WORK/guest SRC=$WORK/src sh "$here/guest/build-file.sh"
		OUT=$WORK/guest sh "$here/guest/fetch-busybox.sh"
		;;
	doom)
		OUT=$WORK/doom SRC=$WORK/src sh "$here/guest/doom/build.sh"
		OUT=$WORK/direct SRC=$WORK/src sh "$here/guest/doom/build-wasm.sh"   # comparison builds, not in the guest
		;;
	rv64) # riscv64 → C → wasm by pisco's lifter (its RV64 front end, crates/lifter/src/rv64.rs; base/linux-rv64)
		(cd "$pisco" && cargo build --release -p pisco -p pisco-lifter &&
			RV_MEM_MB=32 tools/build-app.sh "$WORK/guest/riscv64/coremark.sym" "$WORK/aot/coremark-rv64" &&
			RV_MEM_MB=96 tools/build-app.sh "$WORK/doom/riscv64/doom.sym" "$WORK/aot/doom-rv64") ;;
	rv2c) # (not a default step) the same by rv2c.py, the Python translator rv64.rs was ported from (byte-identical C)
		mkdir -p "$WORK/rv2c"
		sh "$here/rv2c/build.sh" "$WORK/guest/riscv64/coremark.sym" "$WORK/rv2c/coremark-rv.wasm" 32
		sh "$here/rv2c/build.sh" "$WORK/doom/riscv64/doom.sym" "$WORK/rv2c/doom-rv.wasm" 96 ;;
	a64) # aarch64 → C → wasm by pisco's lifter (its AArch64 front end, crates/lifter/src/a64.rs on Capstone; base/linux-a64)
		(cd "$pisco" && cargo build --release -p pisco -p pisco-lifter &&
			A_MEM_MB=32 tools/build-app.sh "$WORK/guest/aarch64/coremark" "$WORK/aot/coremark-a64" &&
			A_MEM_MB=96 tools/build-app.sh "$WORK/doom/aarch64/doom" "$WORK/aot/doom-a64") ;;
	a2c) # (not a default step) the same by a2c.py, the Python translator a64.rs was ported from (byte-identical C;
		# needs python3-capstone)
		mkdir -p "$WORK/a2c"
		sh "$here/a2c/build.sh" "$WORK/guest/aarch64/coremark" "$WORK/a2c/coremark-a64.wasm" 32
		sh "$here/a2c/build.sh" "$WORK/doom/aarch64/doom" "$WORK/a2c/doom-a64.wasm" 96 ;;
	initrd) GUEST=$WORK/guest UNKERNEL=$uk AOT=$WORK/aot/coremark-x64/app.wasm DOOM=$WORK/doom DOOM_AOT=$WORK/aot/doom-x64/app.wasm \
		RV64_CM=$WORK/aot/coremark-rv64/app.wasm RV64_DOOM=$WORK/aot/doom-rv64/app.wasm A64_CM=$WORK/aot/coremark-a64/app.wasm A64_DOOM=$WORK/aot/doom-a64/app.wasm DOOM_FILES=$WORK/doom-files OUT=$WORK/initrd.cpio \
		sh -c 'rm -rf "$DOOM_FILES" && exec sh "$0"' "$here/mkinitrd.sh" ;;
	snapshot)
		node "$here/snapshot.mjs" "$uk" "$uk/vendor/build/kernel/vmlinux32.wasm" "$WORK/initrd.cpio" "$WORK/multiisa.snap" 256 | tee "$WORK/snapshot-timings.txt"
		;;
	aot) # x86-64 → C → wasm: registers in locals in loop functions (their resume entries in a copy, which lets the loops
		# count their rounds too), each function in the file of its callers and a higher inline threshold, so that clang
		# inlines the calls that store and load every register (crates/lifter: LIFTER_LOCAL_REGS, LIFTER_SPLIT_GRAPH).
		# CoreMark 20.7k → 25.0k it/s, Doom's timedemo 4.25 → 4.10 s in the guest; Doom's wasm 1.0 MB gzipped (was 0.5).
		# LIFTER_LR_CALL_BYTES=4000 (crates/lifter/src/backend.rs): rl only where no loop is a loop of calls the copies
		# cost (the runtime, pointers, recursion): CoreMark +17%, Doom -2%, and C programs of many calls not slower.
		# LIFTER_IC=1 (rt/cpu.h IC_CALL): each indirect call and jump caches its last target: Doom -6%, mb qsort -20%.
		# LIFTER_LR_NORET=1: a call to a function that never returns (I_Error) doesn't keep a loop's registers out of rl:
		# Doom's framebuffer copy has them, Doom -3% (CPU -4%), CoreMark and mb the same wasm.
		# LIFTER_ZEXT=1: a 32-bit copy of a register known zero-extended copies it whole, so LLVM's DFA jump threading
		# finds CoreMark's state machine in any file layout (1 file 22.7k → 28.2k, 16 files 20.0k → 24.3k; as is: the same).
		# LIFTER_LIVEOUT=1 LIFTER_LIVEOUT_CALLABI=1: a function writes back only the registers its callers may read after it
		# returns, which compiled code (clang, no IPRA) does only of rax, rdx and the callee-saved ones: Doom's framebuffer
		# loop keeps no dead temporaries across iterations, Doom -7% (guest 3.97 → 3.67 s), mb trees -11%, CoreMark the same.
		# NARROW32 (tools/narrow32.py, when wasm-tools is there): the 32-bit ops in 32 bits, Doom +2%, its wasm 14% smaller.
		(cd "$pisco" && cargo build --release -p pisco -p pisco-lifter &&
			export LIFTER_LOCAL_REGS=1 LIFTER_LR_CALL_BYTES=4000 LIFTER_SPLIT_GRAPH=1 LIFTER_IC=1 LIFTER_LR_NORET=1 LIFTER_ZEXT=1 LIFTER_LIVEOUT=1 LIFTER_LIVEOUT_CALLABI=1 OPT="-O2 -fno-slp-vectorize -mllvm -inline-threshold=1500" &&
			export NARROW32=$(command -v wasm-tools >/dev/null && echo 1 || echo 0) &&
			tools/build-app.sh "$WORK/guest/x86_64/coremark" "$WORK/aot/coremark-x64" &&
			tools/build-app.sh "$WORK/doom/x86_64/doom" "$WORK/aot/doom-x64") ;;
	results) GUEST=$WORK/guest AOT=$WORK/aot/coremark-x64/app.wasm PISCO=$pisco OUT=$WORK/results.json sh "$here/measure-host.sh" ;;
	site)
		[ -d "$WORK/node_modules/esbuild" ] || (cd "$WORK" && npm init -y >/dev/null && npm i esbuild@0.25.12 playwright-core@1.65.2 @xterm/xterm@6 @xterm/addon-fit@0.11)
		SITE=$WORK/site UNKERNEL=$uk NODE_MODULES=$WORK/node_modules KERNEL=$uk/vendor/build/kernel/vmlinux32.wasm \
			INITRD=$WORK/initrd.cpio SNAP=$WORK/multiisa.snap RESULTS=$([ -f "$WORK/results.json" ] && echo "$WORK/results.json" || true) WAD=$WORK/doom/freedoom1.wad DOOM_FILES=$WORK/doom-files sh "$here/web/build.sh"
		echo "serve: node $here/web/serve.mjs $WORK/site 8765   (then open http://127.0.0.1:8765/)"
		;;
	*) echo "unknown step $step" >&2; exit 2 ;;
	esac
done
