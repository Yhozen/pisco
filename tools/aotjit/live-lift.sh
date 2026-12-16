#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tools/aotjit/live-lift.sh elf hot.txt targets.txt out.wasm memory_base table_base: pisco's lift of the hot chunks
# (hot.txt, a chunk start in hex a line; targets.txt may be empty) as a module for a JIT that is already running
# (live.mjs): non-PIC, linked at fixed addresses, with its data at memory_base and its functions at table_base of the
# JIT's own table (it imports both). The guest's memory is where a2w.py's LIVE=1 keeps it, so the lifted code finds
# it as a constant (rt/linux-a64/a64.h's A_FIXED); its registers are its own, copied from the JIT's and back at each
# crossing (live-glue.c), and a chunk that calls nothing keeps them in locals (LIFTER_A64_LOCALS, on unless
# LIFTER_A64_LOCALS=0: an interpreter's switch ran twice as fast in fixtures/a64interp). Each hot
# chunk gets an export h_<hex> (pc) -> where it returned, and the functions that are not lifted call a_jit, the JIT's
# own. A position-independent module would do the same at about half the speed: its every global goes through the GOT
set -euo pipefail
R=$(cd "$(dirname "$0")/../.." && pwd); T=$R/tools/aotjit; P=$R/tools/perf/a64; L=${LIFTER:-$R/target/release/lifter}
[ $# = 6 ] || { echo "usage: live-lift.sh elf hot.txt targets.txt out.wasm memory_base table_base" >&2; exit 2; }
e=$1 h=$2 tg=$3 o=$4 mb=$5 tb=$6; d=$(mktemp -d); trap 'rm -rf "$d"' EXIT
LIFTER_A64_LOCALS=${LIFTER_A64_LOCALS:-1} LIFTER_A64_JIT=1 LIFTER_A64_ONLY="$h" LIFTER_A64_TARGETS="$tg" "$L" "$e" "$d/l.c" > /dev/null 2>&1
{ echo '#include "l_a64.h"'; echo 'u64 a_run(u64 pc); void live_in(void), live_out(void);'; for a in $(cat "$h"); do echo "u64 h_$a(u64 pc) { live_in(); u64 r = c_$a(pc); if (!(r & 1)) r = a_run(r); live_out(); return r; }"; done; } > "$d/h.c"
clang --target=wasm32 -O2 -flto -ffreestanding -nostdlib -I"$P/winc" -w -msimd128 -mbulk-memory -I"$d" -I"$R/rt" \
  -DA_FIXED -DA_FIXED_G=0x1000000 -DA_FIXED_X=0x1000 -DA_FIXED_VR=0x1200 -Wl,--no-entry -Wl,--import-memory \
  -Wl,--import-table -Wl,--import-undefined -Wl,--global-base="$mb" -Wl,--table-base="$tb" -Wl,-z,stack-size=65536 \
  -Wl,--initial-memory=$((300 << 20)) $(for a in $(cat "$h"); do printf -- '-Wl,--export=h_%s ' "$a"; done) \
  -o "$o" "$d"/l*.c "$d/h.c" "$T/live-glue.c"
