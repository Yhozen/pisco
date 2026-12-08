#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 Gabriel Perez <gabriel@garox.org>
# The comparison builds compiled straight to wasm32-wasi (wasi-sdk), to tell
# wasm's own cost from pisco's lifting cost: doomgeneric (the source build.sh
# fetched; no framebuffer, -kwnofb/-kwout only) and CoreMark.
#   OUT=dir SRC=dir [WASI_SDK=dir] sh build-wasm.sh   ->  $OUT/doom.wasm $OUT/coremark.wasm
set -eu
here=$(cd "$(dirname "$0")" && pwd)
OUT=${OUT:?} SRC=${SRC:?}
W=${WASI_SDK:-$HOME/tools/wasi-sdk-34.0-x86_64-linux}/bin
mkdir -p "$OUT"
d=$SRC/doomgeneric/doomgeneric
objs=$(sed -n 's/^objs="\(.*\)"/\1/p' "$here/build.sh")
srcs=$(for o in $objs; do printf '%s/%s.c ' "$d" "$o"; done)
emu="-D_WASI_EMULATED_SIGNAL -D_WASI_EMULATED_MMAN -D_WASI_EMULATED_PROCESS_CLOCKS"
# shellcheck disable=SC2086
"$W/clang" --target=wasm32-wasip1 -O2 -w -DNORMALUNIX -DLINUX -D_DEFAULT_SOURCE $emu -DDOOMGENERIC_RESX=320 -DDOOMGENERIC_RESY=200 \
	-I"$d" $srcs "$here/doomgeneric_kwfb.c" "$here/w_file_kw.c" "$here/wasi-stubs.c" \
	-lwasi-emulated-signal -lwasi-emulated-mman -lwasi-emulated-process-clocks -lm -o "$OUT/doom.wasm"
c=$SRC/coremark   # (guest/build.sh's pinned eembc/coremark)
"$W/clang" --target=wasm32-wasip1 -O2 -I"$c/posix" -I"$c" -DPERFORMANCE_RUN=1 -DFLAGS_STR="\"-O2 wasi-sdk wasm32\"" \
	-DUSE_CLOCK=0 -DUSE_PTHREAD=0 -D_WASI_EMULATED_PROCESS_CLOCKS \
	"$c/core_list_join.c" "$c/core_main.c" "$c/core_matrix.c" "$c/core_state.c" "$c/core_util.c" "$c/posix/core_portme.c" \
	-lwasi-emulated-process-clocks -o "$OUT/coremark.wasm"
ls -l "$OUT/doom.wasm" "$OUT/coremark.wasm"
