#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 Gabriel Perez <gabriel@garox.org>
# Doom for the desktop: doomgeneric with a Wayland window (guest/doomgeneric_wl.c) for x86_64, aarch64 and riscv64, the
# same three files translated to wasm by pisco's lifter, and Freedoom. OUT/image is what mkimage.sh lays into the disk.
#   OUT=dir SRC=dir tools/multiisa/desktop/doom.sh [build] [aot] [tree]      (default: all three)
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd) pisco=$(cd "$(dirname "$0")/../../.." && pwd)
: "${OUT:?}" "${SRC:?}"
for step in ${*:-build aot tree}; do
	case $step in
	build) BACKEND=$here/guest/doomgeneric_wl.c OUT=$OUT SRC=$SRC sh "$here/../guest/doom/build.sh" ;;
	aot) (cd "$pisco"
		LIFTER_AGAIN=0 tools/build-app.sh "$OUT/x86_64/doom" "$OUT/aot/x86_64"
		A_MEM_MB=96 tools/build-app.sh "$OUT/aarch64/doom" "$OUT/aot/aarch64"
		RV_MEM_MB=96 tools/build-app.sh "$OUT/riscv64/doom.sym" "$OUT/aot/riscv64") ;;
	tree)
		t=$OUT/image
		rm -rf "$t"; mkdir -p "$t/wad" "$t/usr/local/bin" "$t/usr/share/doc/freedoom"
		cp "$OUT/freedoom1.wad" "$t/wad/"; cp "$OUT/FREEDOOM-COPYING.txt" "$t/usr/share/doc/freedoom/COPYING.txt"
		for a in x86_64 aarch64 riscv64; do
			mkdir -p "$t/opt/multiisa/$a"
			install -m 755 "$OUT/$a/doom" "$t/opt/multiisa/$a/doom"
			[ ! -f "$OUT/aot/$a/app.wasm" ] || install -m 755 "$OUT/aot/$a/app.wasm" "$t/opt/multiisa/$a/doom.aot.wasm"
		done
		install -m 755 "$here/guest/doom" "$t/usr/local/bin/doom" ;;
	*) echo "unknown step $step" >&2; exit 2 ;;
	esac
done
