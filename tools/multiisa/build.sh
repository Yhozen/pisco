#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 Gabriel Perez <gabriel@garox.org>
# Build the whole multi-ISA demo into WORK (README.md in this folder):
#   tools/multiisa/build.sh WORK [step...]
# Steps (default: all, in order): unkernel guest aot initrd snapshot results site
# Needs: git, clang/lld (LLVM >= 22), zig 0.16, node >= 24, cmake, ninja, bc,
# zstd, e2fsprogs, python3, curl (unkernel's setup.sh checks its own), cargo
# and wasi-sdk 34 for the aot step, qemu-user for the results step, and
# google-chrome for the Chrome rows and the page runner.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
pisco=$(cd "$here/../.." && pwd)
WORK=$(mkdir -p "$1" && cd "$1" && pwd); shift
steps=${*:-unkernel guest aot initrd snapshot results site}
UNKERNEL_REPO=https://github.com/pithings/unkernel
UNKERNEL_BASE=74c2ebd   # branch x86-exp (pithings/unkernel PR 100), 2026-12-06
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
	initrd) GUEST=$WORK/guest UNKERNEL=$uk AOT=$WORK/aot/coremark-x64/app.wasm OUT=$WORK/initrd.cpio sh "$here/mkinitrd.sh" ;;
	snapshot)
		node "$here/snapshot.mjs" "$uk" "$uk/vendor/build/kernel/vmlinux32.wasm" "$WORK/initrd.cpio" "$WORK/multiisa.snap" 256 | tee "$WORK/snapshot-timings.txt"
		;;
	aot) (cd "$pisco" && cargo build --release -p pisco -p pisco-lifter && tools/build-app.sh "$WORK/guest/x86_64/coremark" "$WORK/aot/coremark-x64") ;;
	results) GUEST=$WORK/guest AOT=$WORK/aot/coremark-x64/app.wasm PISCO=$pisco OUT=$WORK/results.json sh "$here/measure-host.sh" ;;
	site)
		[ -d "$WORK/node_modules/esbuild" ] || (cd "$WORK" && npm init -y >/dev/null && npm i esbuild@0.25.12 playwright-core@1.65.2 @xterm/xterm@6 @xterm/addon-fit@0.11)
		SITE=$WORK/site UNKERNEL=$uk NODE_MODULES=$WORK/node_modules KERNEL=$uk/vendor/build/kernel/vmlinux32.wasm \
			INITRD=$WORK/initrd.cpio SNAP=$WORK/multiisa.snap RESULTS=$([ -f "$WORK/results.json" ] && echo "$WORK/results.json" || true) sh "$here/web/build.sh"
		echo "serve: node $here/web/serve.mjs $WORK/site 8765   (then open http://127.0.0.1:8765/)"
		;;
	*) echo "unknown step $step" >&2; exit 2 ;;
	esac
done
