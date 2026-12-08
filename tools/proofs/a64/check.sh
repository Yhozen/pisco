#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tools/proofs/a64/check.sh: the forms of gen.py assembled and lifted, and run in Unicorn. Used by
# tools/proofs/run.sh a64 (before the prover) and by tests/run.sh a64insn (alone, no prover).
#
#   check.sh can          says in one line why the test cannot run here, and exits 1; else nothing, 0
#   check.sh lift <out>   gen.py's forms assembled (llvm-mc) and lifted one word at a time by `lifter --a64-one`:
#                         <out>/glue.h (what prove.py and emu.c read)
#   check.sh test <out>   lift, then <out>/emu (emu.c, built with the real rt/linux-a64/a64.h) runs each form's word
#                         in Unicorn, through a64spec.h and through the lifted C from PROOFS_VECTORS (2000) states.
#                         Prints its summary line. Exit status 1 when the specification differs from Unicorn in any
#                         form, or the lifted C in a form known.txt does not list
#
# Needs llvm-mc and llvm-objcopy, clang, the built lifter, and a python3 that imports unicorn (PROOFS_PYTHON; the
# Unicorn library comes from its wheel: pip install unicorn==2.1.4).
set -uo pipefail
R=$(cd "$(dirname "$0")/../../.." && pwd)
H=$R/tools/proofs/a64
lifter=$R/target/release/lifter
py=${PROOFS_PYTHON:-python3}

can() {
  command -v llvm-mc > /dev/null && command -v llvm-objcopy > /dev/null || { echo "no llvm-mc and llvm-objcopy"; return 1; }
  command -v clang > /dev/null || { echo "no clang for this machine"; return 1; }
  [ -x "$lifter" ] || { echo "no target/release/lifter (cargo build --release -p pisco-lifter)"; return 1; }
  "$py" -c "import unicorn" 2> /dev/null || { echo "no python3 with unicorn (pip install unicorn==2.1.4; PROOFS_PYTHON)"; return 1; }
}

lift() {
  local o=$1
  python3 "$H/gen.py" asm "$o/forms.s" && llvm-mc --triple=aarch64 -mattr=+v8.2a -filetype=obj -o "$o/forms.o" "$o/forms.s" &&
    llvm-objcopy -O binary -j .text "$o/forms.o" "$o/text.bin" || return 1
  python3 "$H/gen.py" one "$o/text.bin" "$o/one.txt" && "$lifter" --a64-one "$o/one.txt" > "$o/lifted.txt" || return 1
  python3 "$H/gen.py" glue "$o/text.bin" "$o/lifted.txt" "$o/glue.h" || return 1
}

test_() {
  local o=$1 rc bad lib
  lift "$o" || return 1
  lib=$("$py" -c "import os, unicorn; print(os.path.join(os.path.dirname(unicorn.__file__), 'lib'))") || return 1
  "$py" - "$o/uc.h" <<'EOF' || return 1
import sys
from unicorn import arm64_const as U, unicorn_const as K
open(sys.argv[1], 'w').write(''.join(f'#define {n} {v}\n' for n, v in (
    ('UC_ARCH_ARM64_', K.UC_ARCH_ARM64), ('UC_MODE_ARM_', K.UC_MODE_ARM), ('UC_PROT_ALL_', K.UC_PROT_ALL),
    ('UC_X0', U.UC_ARM64_REG_X0), ('UC_X29', U.UC_ARM64_REG_X29), ('UC_X30', U.UC_ARM64_REG_X30),
    ('UC_SP', U.UC_ARM64_REG_SP), ('UC_NZCV', U.UC_ARM64_REG_NZCV), ('UC_PC', U.UC_ARM64_REG_PC))))
assert U.UC_ARM64_REG_X28 - U.UC_ARM64_REG_X0 == 28
EOF
  clang -O1 -w -fno-strict-aliasing -I "$o" -I "$R/rt/linux-a64" -I "$H" -DGLUE="\"$o/glue.h\"" -o "$o/emu" "$H/emu.c" \
    "$lib"/libunicorn.so.2 -Wl,-rpath,"$lib" || return 1
  "$o/emu" random "${PROOFS_VECTORS:-2000}" > "$o/emu.log"; rc=$?
  echo "a64: in Unicorn, $(tail -1 "$o/emu.log" | sed 's/^emu: //')"
  [ $rc = 0 ] || { grep ^SPEC "$o/emu.log" | head -5; return 1; }
  # the lifted C may differ from Unicorn, or not be lifted, only in a form known.txt lists
  bad=$(grep -E '^(LIFTED|UNLIFTED) ' "$o/emu.log" | sed 's/^[A-Z]* \([^:]*\):.*/\1/' | while read -r f; do grep -q "^$f " "$H/known.txt" || echo "$f"; done)
  [ -z "$bad" ] || { echo "a64: the lifted C differs from Unicorn in forms known.txt does not list: $(echo $bad)"; grep -E '^(LIFTED|UNLIFTED)' "$o/emu.log" | head -5; return 1; }
}

abs() { mkdir -p "$1" && (cd "$1" && pwd); }
case ${1:-} in
  can) can ;;
  lift) [ $# = 2 ] || { echo "usage: check.sh lift <out>" >&2; exit 2; }; lift "$(abs "$2")" ;;
  test) [ $# = 2 ] || { echo "usage: check.sh test <out>" >&2; exit 2; }; test_ "$(abs "$2")" ;;
  *) echo "usage: check.sh can | lift <out> | test <out>" >&2; exit 2 ;;
esac
