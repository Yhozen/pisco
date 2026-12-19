#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tools/aotjit/live-lift.sh elf hot.txt targets.txt out.wasm memory_base table_base: pisco's lift of the hot chunks
# (hot.txt, a chunk start in hex a line; targets.txt may be empty) as a module for a JIT that is already running
# (live.mjs): non-PIC, linked at fixed addresses, with its data at memory_base and its functions at table_base of the
# JIT's own table (it imports both). The guest's memory is where a2w.py's LIVE=1 keeps it, so the lifted code finds
# it as a constant (rt/linux-a64/a64.h's A_FIXED); its registers are its own, copied from the JIT's and back at each
# crossing (live-glue.c), and a chunk that calls nothing keeps them in locals (LIFTER_A64_LOCALS, on unless
# LIFTER_A64_LOCALS=0: an interpreter's switch ran twice as fast in fixtures/a64interp); a chunk is not entered again
# after its calls (LIFTER_A64_NORET, on unless LIFTER_A64_NORET=0: the JIT runs the rest of that function). Each hot
# chunk gets an export h_<hex> (pc) -> where it returned, and the functions that are not lifted call a_jit, the JIT's
# own; the chunks that are not hot get no function and no slot in its table, and the program's bytes are not in it
# (LIFTER_A64_NOSEGS: they are in the JIT's memory), so that a lift costs what its hot code does. A position-independent module would do the same at about half the speed: its every global goes through the GOT.
# Each file is compiled on a core of its own and linked with LTO (LIVE_LTO=full, the default; thin, or none: about half
# the time, as live.mjs's QUICK first lift has it, and slower code); LIVE_OPT is clang's level (default -O2). h_<hex>
# does not take its chunk's code inline (that doubled every chunk under LTO)
set -euo pipefail
R=$(cd "$(dirname "$0")/../.." && pwd); T=$R/tools/aotjit; P=$R/tools/perf/a64; L=${LIFTER:-$R/target/release/lifter}
[ $# = 6 ] || { echo "usage: live-lift.sh elf hot.txt targets.txt out.wasm memory_base table_base" >&2; exit 2; }
e=$1 h=$2 tg=$3 o=$4 mb=$5 tb=$6; d=$(mktemp -d); trap 'rm -rf "$d"' EXIT
# LIVE_C=dir: the lift is there already (live.mjs's lifter, which analysed the program at the start)
if [ -n "${LIVE_C:-}" ]; then cp "$LIVE_C"/l*.c "$LIVE_C"/l_a64.h "$d"/
else LIFTER_A64_LOCALS=${LIFTER_A64_LOCALS:-1} LIFTER_A64_NORET=${LIFTER_A64_NORET:-1} LIFTER_A64_MAXT=${LIFTER_A64_MAXT-1000} LIFTER_A64_NOSEGS=1 LIFTER_A64_JIT=1 LIFTER_A64_ONLY="$h" LIFTER_A64_TARGETS="$tg" "$L" "$e" "$d/l.c" > /dev/null 2>&1; fi
# LIVE_CROSS=0: the entries do not count where they came from (live-glue.c's CROSS: no lift will come after this one)
cross='live_cross();'; [ "${LIVE_CROSS:-1}" = 0 ] && cross=
{ echo '#include "l_a64.h"'; echo 'u64 a_run(u64 pc); void live_in(void), live_out(void), live_cross(void);'; for a in $(cat "$h"); do echo "u64 h_$a(u64 pc) { live_in(); $cross u64 r; [[clang::noinline]] r = c_$a(pc); if (!(r & 1)) r = a_run(r); live_out(); return r; }"; done; } > "$d/h.c"
# each file compiled on a core of its own, then linked. LIVE_CG, clang's code generation flags (the link's too, under
# LTO), default -mllvm -disable-machine-licm: MachineLICM hoists the i32.const 0 that every global's load and store
# shares out of the loops, and WebAssembly Register Stackify then puts it back at each of thousands of uses, shrinking
# its live interval each time (quadratic): a frame chunk of 512 calls took 4.6 s to compile, 1.3 without, and the code
# ran as fast (fixtures/a64mega's frames, fixtures/a64bench); and -mllvm -vectorize-slp=false: the SLP vectorizer took 11
# of the 18 s that a frame of 2,048 calls took to compile (6 without), with frames as fast. LIVE_CG= (empty) keeps clang's default
cg=${LIVE_CG--mllvm -disable-machine-licm -mllvm -vectorize-slp=false}
case ${LIVE_LTO:-full} in full) lto=-flto ;; thin) lto="-flto=thin" ;; none) lto= ;; *) echo "live-lift.sh: LIVE_LTO is full, thin or none" >&2; exit 2 ;; esac
cf=(--target=wasm32 ${LIVE_OPT:--O2} $lto -ffreestanding -nostdlib -I"$P/winc" -w -msimd128 -mbulk-memory -I"$d" -I"$R/rt"
  -DA_FIXED -DA_FIXED_G=0x1000000 -DA_FIXED_X=0x1000 -DA_FIXED_VR=0x1200 $cg)
cp "$T/live-glue.c" "$d/glue.c"; src=("$d"/l*.c "$d/h.c" "$d/glue.c")
for c in "${src[@]}"; do clang "${cf[@]}" -c "$c" -o "${c%.c}.o" & done
for j in $(jobs -p); do wait "$j"; done
clang "${cf[@]}" $(for f in $cg; do [ "$f" = -mllvm ] || printf -- "-Wl,-mllvm,%s " "$f"; done) -Wl,--thinlto-jobs=0 -Wl,--no-entry -Wl,--import-memory \
  -Wl,--import-table -Wl,--import-undefined -Wl,--global-base="$mb" -Wl,--table-base="$tb" -Wl,-z,stack-size=65536 \
  -Wl,--initial-memory=$((300 << 20)) $(for a in $(cat "$h"); do printf -- '-Wl,--export=h_%s ' "$a"; done) \
  -o "$o" "${src[@]/%.c/.o}"
