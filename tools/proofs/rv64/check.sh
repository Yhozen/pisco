#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tools/proofs/rv64/check.sh: the forms of gen.py assembled and lifted, and run in Unicorn. Used by
# tools/proofs/run.sh rv64 (before the prover) and by tests/run.sh rv64insn (alone, no prover). The x86 leg's
# native.sh; Unicorn stands in for the CPU, as this machine is no RISC-V one.
#
#   check.sh can          says in one line why the test cannot run here, and exits 1; else nothing, 0
#   check.sh lift <out>   gen.py's forms assembled (llvm-mc) and lifted by target/release/lifter --rv64-one, the C the
#                         RV64 front end writes for one instruction: <out>/one.txt, glue.h (what prove.py reads)
#   check.sh test <out>   lift; rounding.c, rv64.h's rounding modes against this machine's (PROOFS_ROUNDING inputs per
#                         operation and mode, 200000); then each form's bytes run in Unicorn, through rvspec.h (and
#                         rvfspec.h) and through the lifted C (<out>/emu: emu.c with the real rt/linux-rv64/rv64.h)
#                         from PROOFS_VECTORS (2000)
#                         register states; then, with wasi-sdk and Node, the lifted C again built for wasm32 as an
#                         app's is (wasm.c), from PROOFS_WASM_VECTORS (300). Prints a summary line for each. Exit status
#                         1 when rounding.c finds a difference, the specification differs from Unicorn in any form,
#                         or the lifted C in a form known.txt does not list
#
# Needs llvm-mc, clang, the built lifter, and Unicorn 2.1's C library and headers: PyPI's unicorn wheel has them
# (pip install unicorn==2.1.4; PROOFS_PYTHON names the python3 it is installed for).
set -uo pipefail
R=$(cd "$(dirname "$0")/../../.." && pwd)
H=$R/tools/proofs/rv64
lifter=$R/target/release/lifter
py=${PROOFS_PYTHON:-python3}
export PYTHONDONTWRITEBYTECODE=1

# the folder of the unicorn Python package: its include/ and lib/libunicorn.so.2
unicorn() { local u; u=$("$py" -c 'import os, unicorn; print(os.path.dirname(unicorn.__file__))' 2> /dev/null) && [ -f "$u/lib/libunicorn.so.2" ] && [ -f "$u/include/unicorn/unicorn.h" ] && echo "$u"; }

can() {
  command -v llvm-mc > /dev/null || { echo "no llvm-mc (it assembles the forms)"; return 1; }
  command -v clang > /dev/null || { echo "no clang for this machine"; return 1; }
  unicorn > /dev/null || { echo "no Unicorn (pip install unicorn==2.1.4; PROOFS_PYTHON names the python3 it is installed for)"; return 1; }
  [ -x "$lifter" ] || { echo "no target/release/lifter (cargo build --release -p pisco-lifter)"; return 1; }
}

lift() {
  local o=$1
  python3 "$H/gen.py" words "$o" && "$lifter" --rv64-one "$o/words.txt" > "$o/one.txt" && python3 "$H/gen.py" glue "$o"
}

# the forms the lifted C may differ in (known.txt): all of them, or (wasm) those with a kind other than host-libm
known() { sed 's/#.*//' "$H/known.txt" | awk -v w="$1" 'NF > 1 { for (i = 2; i <= NF; i++) if (!w || $i != "host-libm") { print $1; break } }'; }

# verdict <log> <wasm or empty>: the summary line; status 1 when the specification differs from Unicorn, or the lifted
# C in a form known.txt does not list, or (on this machine, from its 2,000 states) no longer in one it does
verdict() {
  local bad gone
  tail -1 "$1"
  grep -q ^SPEC "$1" && { grep ^SPEC "$1" | head -5; return 1; }
  bad=$(grep ^LIFTED "$1" | sed 's/^LIFTED \([^:]*\):.*/\1/' | grep -vxF -f <(known "$2"))
  [ -z "$bad" ] || { echo "rv64: the lifted C differs from Unicorn in forms known.txt does not list: $(echo $bad)"; grep ^LIFTED "$1" | grep -F "$(echo "$bad" | head -3)" | cut -c1-300; return 1; }
  [ -n "$2" ] || gone=$(known "" | grep -vxF -f <(grep ^LIFTED "$1" | sed 's/^LIFTED \([^:]*\):.*/\1/'))
  [ -z "${gone:-}" ] || { echo "rv64: known.txt lists forms whose lifted C no longer differs: $(echo $gone)"; return 1; }
}

test_() {
  local o=$1 u e rc=0 w=${WASI_SDK:-$HOME/tools/wasi-sdk-34.0-x86_64-linux}
  lift "$o" || return 1
  # the rounding modes' slow path, against this machine's (rounding.c)
  clang -O1 -frounding-math -w -I "$R/rt/linux-rv64" -o "$o/rounding" "$H/rounding.c" -lm || return 1
  "$o/rounding" "${PROOFS_ROUNDING:-200000}" > "$o/rounding.log" || { head -12 "$o/rounding.log"; rc=1; }
  tail -1 "$o/rounding.log"
  u=$(unicorn) || { echo "rv64: no Unicorn"; return 1; }
  clang -O1 -w -fno-strict-aliasing -frounding-math -I "$R/rt/linux-rv64" -I "$H" -I "$u/include" -DGLUE="\"$o/glue.h\"" -o "$o/emu" "$H/emu.c" \
    "$u/lib/libunicorn.so.2" -Wl,-rpath,"$u/lib" -lm || return 1
  "$o/emu" random "${PROOFS_VECTORS:-2000}" > "$o/emu.log"; e=$?
  # (1: the specification differs, which verdict says; any other status, a trap or a crash, left the log unfinished)
  [ $e -le 1 ] || { echo "rv64: emu stopped with status $e before the last form (a trap in the lifted C, or a crash)"; return 1; }
  verdict "$o/emu.log" "" || rc=1
  # the same forms' lifted C built as PISCO builds an app's (wasi-sdk, wasm32), run in Node from the same inputs
  if [ -x "$w/bin/clang" ] && command -v node > /dev/null; then
    "$w/bin/clang" --target=wasm32-wasip1 -mbulk-memory -msimd128 -mnontrapping-fptoint -msign-ext -O2 -fno-strict-aliasing -ffreestanding -Wno-everything \
      -I "$R/rt" -I "$R/rt/linux-rv64" -I "$H" -DGLUE="\"$o/glue.h\"" -o "$o/wasm.wasm" "$H/wasm.c" || return 1
    "$o/emu" runs "${PROOFS_WASM_VECTORS:-300}" 0 | node --no-warnings "$H/wasm.mjs" "$o/wasm.wasm" > "$o/wasm.bin" || return 1
    "$o/emu" random "${PROOFS_WASM_VECTORS:-300}" 0 "$o/wasm.bin" > "$o/emu-wasm.log"; e=$?
    [ $e -le 1 ] || { echo "rv64: emu (the lifted C as wasm) stopped with status $e before the last form"; return 1; }
    verdict "$o/emu-wasm.log" wasm || rc=1
    rm -f "$o/wasm.bin"
  else
    echo "rv64: the lifted C not run as wasm: no wasi-sdk in $w (tools/setup-toolchain.sh wasi) or no node"
  fi
  return $rc
}

abs() { mkdir -p "$1" && (cd "$1" && pwd); }
case ${1:-} in
  can) can ;;
  lift) [ $# = 2 ] || { echo "usage: check.sh lift <out>" >&2; exit 2; }; lift "$(abs "$2")" ;;
  test) [ $# = 2 ] || { echo "usage: check.sh test <out>" >&2; exit 2; }; test_ "$(abs "$2")" ;;
  *) echo "usage: check.sh can | lift <out> | test <out>" >&2; exit 2 ;;
esac
