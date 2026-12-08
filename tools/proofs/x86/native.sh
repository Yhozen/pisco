#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tools/proofs/x86/native.sh: the forms of gen.py assembled and lifted, and run on this machine's CPU. Used by
# tools/proofs/run.sh x86 (before the prover) and by tests/run.sh insn (alone, no prover).
#
#   native.sh can          says in one line why the CPU test cannot run here, and exits 1; else nothing, 0
#   native.sh lift <out>   gen.py's 1,506 test functions assembled (as, ld) and lifted by target/release/lifter as any
#                          program is: <out>/forms.c, glue.h, and stub/ (what prove.py reads)
#   native.sh test <out>   lift, then <out>/native (native.c, built with the real rt/cpu.h) runs each form's bytes on
#                          the CPU, through x86spec.h and through the lifted C from PROOFS_VECTORS (2000) register
#                          states. Prints its summary line. Exit status 1 when the specification differs from the CPU
#                          in any form, or the lifted C in a form known.txt does not list
#
# Needs x86-64, GNU as and ld, objcopy, python3, clang, and the built lifter.
set -uo pipefail
R=$(cd "$(dirname "$0")/../../.." && pwd)
H=$R/tools/proofs/x86
lifter=$R/target/release/lifter

can() {
  [ "$(uname -m)" = x86_64 ] || { echo "it runs the forms on the CPU: it needs an x86-64 machine"; return 1; }
  command -v as > /dev/null && command -v ld > /dev/null && command -v objcopy > /dev/null || { echo "no GNU as, ld and objcopy for x86-64"; return 1; }
  command -v python3 > /dev/null || { echo "no python3"; return 1; }
  command -v clang > /dev/null || { echo "no clang for this machine"; return 1; }
  [ -x "$lifter" ] || { echo "no target/release/lifter (cargo build --release -p pisco-lifter)"; return 1; }
}

lift() {
  local o=$1
  mkdir -p "$o/stub"
  python3 "$H/gen.py" asm "$o/forms.s" && as -o "$o/forms.o" "$o/forms.s" && ld -static -o "$o/forms.elf" "$o/forms.o" && nm "$o/forms.elf" > "$o/forms.nm" || return 1
  "$lifter" "$o/forms.elf" "$o/forms.c" > "$o/lift.log" 2>&1 || { tail -3 "$o/lift.log"; return 1; }
  grep -q "not lifted yet, in the other functions: 0 instructions" "$o/lift.log" || { echo "x86: the lifter left instructions of the test functions unlifted, see $o/lift.log"; return 1; }
  python3 "$H/gen.py" glue "$o/forms.nm" "$o/glue.h" || return 1
  # rt/cpu.h includes wasm_simd128.h, which only a compiler for wasm has: its names, declared (no test function uses SSE)
  { echo "typedef struct { unsigned long long q_[2]; } v128_t;"
    grep -oh "wasm_[a-z0-9]*_[a-z0-9_]*" "$R/rt/cpu.h" "$R/rt/avx.h" | sort -u | while read -r f; do
      case $f in *_bitmask|*_extract_lane) echo "unsigned $f();";; *) echo "v128_t $f();";; esac; done; } > "$o/stub/wasm_simd128.h"
}

test_() {
  local o=$1 rc bad
  lift "$o" || return 1
  objcopy -L _start "$o/forms.o" "$o/forms-native.o" && clang -O1 -w -I "$o/stub" -I "$R/rt" -I "$H" -DLIFTED="\"$o/forms.c\"" -DGLUE="\"$o/glue.h\"" \
    -o "$o/native" "$H/native.c" "$H/call.s" "$o/forms-native.o" || return 1
  "$o/native" random "${PROOFS_VECTORS:-2000}" > "$o/native.log"; rc=$?
  echo "x86: on this CPU, $(tail -1 "$o/native.log" | sed 's/^native: //')"
  [ $rc = 0 ] || { grep ^SPEC "$o/native.log" | head -5; return 1; }
  # the lifted C may differ from the CPU only in a form known.txt lists
  bad=$(grep ^LIFTED "$o/native.log" | sed 's/^LIFTED \([^:]*\):.*/\1/' | while read -r f; do grep -q "^$f " "$H/known.txt" || echo "$f"; done)
  [ -z "$bad" ] || { echo "x86: the lifted C differs from the CPU in forms known.txt does not list: $(echo $bad)"; grep ^LIFTED "$o/native.log" | head -5; return 1; }
}

# (the out folder as an absolute path: the compiler includes the lifted C by its name)
abs() { mkdir -p "$1" && (cd "$1" && pwd); }
case ${1:-} in
  can) can ;;
  lift) [ $# = 2 ] || { echo "usage: native.sh lift <out>" >&2; exit 2; }; lift "$(abs "$2")" ;;
  test) [ $# = 2 ] || { echo "usage: native.sh test <out>" >&2; exit 2; }; test_ "$(abs "$2")" ;;
  *) echo "usage: native.sh can | lift <out> | test <out>" >&2; exit 2 ;;
esac
