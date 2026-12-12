#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tools/proofs/a64/check.sh: the forms of gen.py assembled and lifted, and run in Unicorn. Used by
# tools/proofs/run.sh a64 (before the prover) and by tests/run.sh a64insn (alone, no prover).
#
#   check.sh can          says in one line why the test cannot run here, and exits 1; else nothing, 0
#   check.sh lift <out>   gen.py's forms assembled (llvm-mc) and lifted one word at a time by `lifter --a64-one`:
#                         <out>/glue.h (what prove.py and emu.c read)
#   check.sh test <out>   lift, then <out>/emu (emu.c, built with the real rt/linux-a64/a64.h) runs each form's word
#                         in Unicorn, through a64spec.h and through the lifted C from PROOFS_VECTORS (2000) states;
#                         with wasi-sdk, that C is linked as an app's is (intlink.c: wasm32, threads, -matomics), not
#                         run. Then the same for fpgen.py's floating-point, vector and SIMD&FP load and store forms
#                         (<out>/fp: fpemu.c, a64fspec.h for the scalar floating point, Unicorn alone for the rest),
#                         and with wasi-sdk and Node, their lifted C again built for wasm32 as an app's is (fpwasm.c),
#                         from PROOFS_WASM_VECTORS (300) states. Prints a summary line for each. Exit status 1 when a
#                         specification differs from Unicorn in any form, or the lifted C differs, is not lifted, is
#                         compared with nothing or has undefined behaviour in C in a form known.txt does not list
#                         with that kind (verdict), or it does not link as wasm (but for known.txt's `intlink` line)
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
  python3 "$H/gen.py" asm "$o/forms.s" && llvm-mc --triple=aarch64 -mattr=+v8.5a,+rcpc,+rcpc-immo,+jsconv,+lse,+ssbs,+sb,+flagm,+altnzcv,+ccdp,+mte,+sve -filetype=obj -o "$o/forms.o" "$o/forms.s" &&
    llvm-objcopy -O binary -j .text "$o/forms.o" "$o/text.bin" || return 1
  python3 "$H/gen.py" one "$o/text.bin" "$o/one.txt" && "$lifter" --a64-one "$o/one.txt" > "$o/lifted.txt" || return 1
  python3 "$H/gen.py" glue "$o/text.bin" "$o/lifted.txt" "$o/glue.h" || return 1
  # fpgen.py's forms, the same way, in <out>/fp
  mkdir -p "$o/fp" && python3 "$H/fpgen.py" asm "$o/fp/forms.s" &&
    llvm-mc --triple=aarch64 -mattr=+v8.3a,+rcpc,+rcpc-immo,+jsconv,+flagm,+altnzcv,+fullfp16,+dotprod,+crc,+aes,+sha2,+sha3,+sm4,+i8mm,+rdm,+complxnum,+fp16fml,+fptoint -filetype=obj -o "$o/fp/forms.o" "$o/fp/forms.s" &&
    llvm-objcopy -O binary -j .text "$o/fp/forms.o" "$o/fp/text.bin" || return 1
  python3 "$H/fpgen.py" one "$o/fp/text.bin" "$o/fp/one.txt" && "$lifter" --a64-one "$o/fp/one.txt" > "$o/fp/lifted.txt" || return 1
  python3 "$H/fpgen.py" glue "$o/fp/text.bin" "$o/fp/lifted.txt" "$o/fp/glue.h" > /dev/null || return 1
}

# verdict <log> <leg>: status 1 when the lifted C differs from Unicorn, is not lifted, is compared with nothing (Unicorn
# stops on every vector), or has undefined behaviour in C (ubcheck.h), in a form known.txt does not list with that kind:
# its `ub` excuses only a UB line, so a form listed for undefined behaviour still fails when its result differs, and
# its other kinds excuse only the other lines
verdict() {
  local bad
  bad=$(grep -E '^(LIFTED|UNLIFTED|UNTESTED|UB) ' "$1" | sed 's/^\([A-Z]*\) \([^:]*\):.*/\1 \2/' | sort -u | while read -r k f; do
    ks=$(awk -v f="$f" '$1 == f { sub(/#.*/, ""); for (i = 2; i <= NF; i++) print $i }' "$H/known.txt")
    if [ "$k" = UB ]; then printf '%s\n' "$ks" | grep -qx ub || echo "$f"
    else printf '%s\n' "$ks" | grep -vx ub | grep -q . || echo "$f"; fi
  done | sort -u)
  [ -z "$bad" ] || { echo "$2: the lifted C differs from Unicorn, or is not checked, in forms known.txt does not list: $(echo $bad)"; grep -E '^(LIFTED|UNLIFTED|UNTESTED|UB)' "$1" | head -5 | cut -c1-300; return 1; }
}

test_() {
  local o=$1 rc e lib w=${WASI_SDK:-$HOME/tools/wasi-sdk-34.0-x86_64-linux} ubsan="-fsanitize=undefined -fno-sanitize=alignment,function -fsanitize-minimal-runtime"
  lift "$o" || return 1
  lib=$("$py" -c "import os, unicorn; print(os.path.join(os.path.dirname(unicorn.__file__), 'lib'))") || return 1
  "$py" - "$o/uc.h" <<'EOF' || return 1
import sys
from unicorn import arm64_const as U, unicorn_const as K
open(sys.argv[1], 'w').write(''.join(f'#define {n} {v}\n' for n, v in (
    ('UC_ARCH_ARM64_', K.UC_ARCH_ARM64), ('UC_MODE_ARM_', K.UC_MODE_ARM), ('UC_PROT_ALL_', K.UC_PROT_ALL),
    ('UC_X0', U.UC_ARM64_REG_X0), ('UC_X29', U.UC_ARM64_REG_X29), ('UC_X30', U.UC_ARM64_REG_X30),
    ('UC_SP', U.UC_ARM64_REG_SP), ('UC_NZCV', U.UC_ARM64_REG_NZCV), ('UC_PC', U.UC_ARM64_REG_PC),
    ('UC_Q0', U.UC_ARM64_REG_Q0), ('UC_FPCR', U.UC_ARM64_REG_FPCR), ('UC_FPSR', U.UC_ARM64_REG_FPSR),
    # (uc_ctl's code for writing the CPU model, UC_CTL(UC_CTL_CPU_MODEL, 1, UC_CTL_IO_WRITE), and the model with
    # pointer authentication, RCpc and JSCVT)
    ('UC_CTL_CPU_MODEL_W', K.UC_CTL_CPU_MODEL | 1 << 26 | K.UC_CTL_IO_WRITE << 30), ('UC_CPU_A64_MAX', U.UC_CPU_ARM64_MAX))))
assert U.UC_ARM64_REG_Q31 - U.UC_ARM64_REG_Q0 == 31
assert U.UC_ARM64_REG_X28 - U.UC_ARM64_REG_X0 == 28
EOF
  # (UBSan's checks, with ubcheck.h's handlers in place of its runtime: compiled with them, linked without)
  clang -O1 -w -fno-strict-aliasing $ubsan -I "$o" -I "$R/rt/linux-a64" -I "$H" -DGLUE="\"$o/glue.h\"" -c -o "$o/emu.o" "$H/emu.c" || return 1
  clang -o "$o/emu" "$o/emu.o" "$lib"/libunicorn.so.2 -Wl,-rpath,"$lib" || return 1
  "$o/emu" random "${PROOFS_VECTORS:-2000}" > "$o/emu.log"; rc=$?
  echo "a64: in Unicorn, $(tail -1 "$o/emu.log" | sed 's/^emu: //')"
  [ $rc = 0 ] || { grep ^SPEC "$o/emu.log" | head -5; return 1; }
  # the lifted C may differ from Unicorn, or not be lifted, only in a form known.txt lists
  verdict "$o/emu.log" a64 || return 1
  # the same forms' lifted C linked as an app's is (intlink.c: wasm32 with threads and -matomics); not run. known.txt
  # has a line `intlink ...` while it does not link
  if [ -x "$w/bin/clang" ]; then
    local known=0 linked=0; grep -q '^intlink ' "$H/known.txt" && known=1
    "$w/bin/clang" --target=wasm32-wasip1-threads -matomics -mbulk-memory -msimd128 -mnontrapping-fptoint -msign-ext -O2 -fno-strict-aliasing -Wno-everything \
      -I "$R/rt" -I "$R/rt/linux-a64" -I "$H" -DGLUE="\"$o/glue.h\"" -o "$o/intlink.wasm" "$H/intlink.c" > "$o/intlink.log" 2>&1 && linked=1
    if [ $linked = 1 ] && [ $known = 0 ]; then echo "a64: the lifted C links as wasm (wasm32 with threads, -matomics)"
    elif [ $linked = 1 ]; then echo "a64: the lifted C links as wasm, and known.txt says it does not"; return 1
    elif [ $known = 1 ]; then echo "a64: the lifted C does not link as wasm, as known.txt says"
    else echo "a64: the lifted C does not link as wasm (intlink.c):"; grep -o 'undefined symbol: [A-Za-z_0-9]*' "$o/intlink.log" | sort | uniq -c; return 1
    fi
  fi
  # floating point and SIMD (fpgen.py)
  clang -O1 -w -fno-strict-aliasing $ubsan -I "$o" -I "$R/rt/linux-a64" -I "$H" -DGLUE="\"$o/fp/glue.h\"" -c -o "$o/fp/fpemu.o" "$H/fpemu.c" || return 1
  clang -o "$o/fp/fpemu" "$o/fp/fpemu.o" "$lib"/libunicorn.so.2 -Wl,-rpath,"$lib" -lm || return 1
  "$o/fp/fpemu" random "${PROOFS_VECTORS:-2000}" > "$o/fp/fpemu.log"; e=$?
  [ $e -le 1 ] || { echo "a64: fpemu stopped with status $e before the last form (a crash)"; return 1; }
  tail -1 "$o/fp/fpemu.log"
  [ $e = 0 ] || { grep ^SPEC "$o/fp/fpemu.log" | head -5 | cut -c1-300; rc=1; }
  verdict "$o/fp/fpemu.log" "a64 fp" || rc=1
  # the same forms' lifted C built as PISCO builds an app's (wasi-sdk, wasm32), run in Node from the same inputs
  if [ -x "$w/bin/clang" ] && command -v node > /dev/null; then
    "$w/bin/clang" --target=wasm32-wasip1 -mbulk-memory -msimd128 -mnontrapping-fptoint -msign-ext -O2 -fno-strict-aliasing -ffreestanding -Wno-everything \
      -I "$R/rt" -I "$R/rt/linux-a64" -I "$H" -DGLUE="\"$o/fp/glue.h\"" -o "$o/fp/fpwasm.wasm" "$H/fpwasm.c" -lm || return 1
    "$o/fp/fpemu" runs "${PROOFS_WASM_VECTORS:-300}" 0 | node --no-warnings "$R/tools/proofs/rv64/wasm.mjs" "$o/fp/fpwasm.wasm" > "$o/fp/wasm.bin" || return 1
    "$o/fp/fpemu" random "${PROOFS_WASM_VECTORS:-300}" 0 "$o/fp/wasm.bin" > "$o/fp/fpemu-wasm.log"; e=$?
    [ $e -le 1 ] || { echo "a64: fpemu (the lifted C as wasm) stopped with status $e before the last form"; return 1; }
    tail -1 "$o/fp/fpemu-wasm.log"
    verdict "$o/fp/fpemu-wasm.log" "a64 fp (wasm)" || rc=1
    rm -f "$o/fp/wasm.bin"
  else
    echo "a64: the floating-point forms not run as wasm: no wasi-sdk in $w (tools/setup-toolchain.sh wasi) or no node"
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
