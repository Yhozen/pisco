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
#                          states (PROOFS_SEED: another set of states than the fixed one, 0; `native show <form>
#                          <vector> <seed>` makes one again); then, with wasi-sdk and Node, the lifted C again built
#                          for wasm32 as an app's is (wasm.c), from the same states against the same CPU. Prints a
#                          summary line for each. Exit status 1 when the specification differs from the CPU in any
#                          form, or the lifted C (either build) in a form known.txt does not list (kind `wasm`: the
#                          wasm build's alone)
#
# Needs x86-64, GNU as and ld, objcopy, python3, clang, and the built lifter; for the wasm run, wasi-sdk (WASI_SDK,
# default ~/tools/wasi-sdk-34.0-x86_64-linux: tools/setup-toolchain.sh wasi) and node, else it says so in one line.
set -uo pipefail
R=$(cd "$(dirname "$0")/../../.." && pwd)
H=$R/tools/proofs/x86
lifter=$R/target/release/lifter

can() {
  [ "$(uname -m)" = x86_64 ] || { echo "it runs the forms on the CPU: it needs an x86-64 machine"; return 1; }
  command -v as > /dev/null && command -v ld > /dev/null && command -v objcopy > /dev/null || { echo "no GNU as, ld and objcopy for x86-64"; return 1; }
  command -v python3 > /dev/null || { echo "no python3"; return 1; }
  command -v clang > /dev/null || { echo "no clang for this machine"; return 1; }
  grep -qw avx2 /proc/cpuinfo || { echo "the forms of the vector unit need a CPU with AVX2"; return 1; }
  [ -x "$lifter" ] || { echo "no target/release/lifter (cargo build --release -p pisco-lifter)"; return 1; }
}

lift() {
  local o=$1
  mkdir -p "$o/stub"
  python3 "$H/gen.py" asm "$o/forms.s" && as -o "$o/forms.o" "$o/forms.s" && ld -static -o "$o/forms.elf" "$o/forms.o" && nm "$o/forms.elf" > "$o/forms.nm" || return 1
  "$lifter" "$o/forms.elf" "$o/forms.c" > "$o/lift.log" 2>&1 || { tail -3 "$o/lift.log"; return 1; }
  grep -q "not lifted yet, in the other functions: 0 instructions" "$o/lift.log" || { echo "x86: the lifter left instructions of the test functions unlifted, see $o/lift.log"; return 1; }
  python3 "$H/gen.py" glue "$o/forms.nm" "$o/glue.h" || return 1
  stub "$o/stub"
}

# stub <dir>: <dir>/wasm_simd128.h for a build of the lifted C for this machine (seq.sh uses it too)
stub() {
  # rt/cpu.h includes wasm_simd128.h, which only a compiler for wasm has: its names, each a stop for this machine's
  # build (native.c's native_no_wasm: the lifted C that reaches one runs as wasm only) and a function without a body
  # for the prover's (no form it proves reaches one)
  { echo "typedef struct { unsigned long long q_[2]; } v128_t;"
    echo "#ifdef __CPROVER__"
    grep -oh "wasm_[a-z0-9]*_[a-z0-9_]*" "$R/rt/cpu.h" "$R/rt/avx.h" | sort -u | while read -r f; do
      case $f in *_bitmask|*_extract_lane) echo "unsigned $f();";; *) echo "v128_t $f();";; esac; done
    echo "#else"
    echo "__attribute__((noreturn)) void native_no_wasm(void);"
    grep -oh "wasm_[a-z0-9]*_[a-z0-9_]*" "$R/rt/cpu.h" "$R/rt/avx.h" | sort -u | while read -r f; do
      case $f in *_bitmask|*_extract_lane) echo "#define $f(...) (native_no_wasm(), 0u)";; *) echo "#define $f(...) (native_no_wasm(), (v128_t){{0, 0}})";; esac; done
    echo "#endif"; } > "$1/wasm_simd128.h"
}

# the differences the lifted C may have from the CPU (known.txt), as "<form> <kind>": built as wasm, all it lists;
# built for this machine, the lines without `wasm` (a difference of the wasm build alone). `result` allows `nan` too
# (native.c's kinds: nan, result, stop); a line with `wasm` alone allows any
known() {
  sed 's/#.*//' "$H/known.txt" | awk -v w="$1" 'NF > 1 { m = 0; e = 0; for (i = 2; i <= NF; i++) { m += $i == "wasm"; e += $i == "either" }
    if (m && !w) next
    if (m + e == NF - 1) { print $1 " result"; print $1 " nan"; print $1 " stop"; next }
    for (i = 2; i <= NF; i++) if ($i != "wasm" && $i != "either") { print $1 " " $i; if ($i == "result") print $1 " nan" } }'
}
# unlisted <log> <wasm or empty>: the differences of the lifted C there that known.txt does not list
unlisted() { grep ^LIFTED "$1" | sed 's/^LIFTED \([^ :]*\) \([a-z]*\):.*/\1 \2/' | grep -vxF -f <(known "$2"); }
# gone <log> <wasm or empty>: the forms known.txt lists for that build that do not differ there (take them off the
# list); a line with `ub` is the prover's alone and not asked, nor one with `either`
gone() {
  sed 's/#.*//' "$H/known.txt" | awk -v w="$2" 'NF > 1 { m = 0; u = 0; for (i = 2; i <= NF; i++) { m += $i == "wasm"; u += $i == "ub" || $i == "either" }
    if ((m && !w) || u) next; print $1 }' | grep -vxF -f <(grep ^LIFTED "$1" | sed 's/^LIFTED \([^ :]*\) .*/\1/')
}

# shown <log> <forms and kinds>: the log's report of those forms, first ones first (the last line, the list, is what a
# failed step shows)
shown() { echo "$2" | awk '{ print "^LIFTED " $1 " " }' | head -4 | while IFS= read -r f; do grep -m1 -A2 "$f" "$1"; done; }

test_() {
  local o=$1 rc bad n=${PROOFS_VECTORS:-2000} seed=${PROOFS_SEED:-} w=${WASI_SDK:-$HOME/tools/wasi-sdk-34.0-x86_64-linux} s
  lift "$o" || return 1
  objcopy -L _start "$o/forms.o" "$o/forms-native.o" && clang -O1 -w -I "$o/stub" -I "$R/rt" -I "$H" -DLIFTED="\"$o/forms.c\"" -DGLUE="\"$o/glue.h\"" \
    -o "$o/native" "$H/native.c" "$H/call.s" "$o/forms-native.o" -lm || return 1
  "$o/native" random "$n" "${seed:-0}" > "$o/native.log"; rc=$?
  echo "x86: on this CPU${seed:+ from seed $seed}, $(tail -1 "$o/native.log" | sed 's/^native: //')"
  [ $rc = 0 ] || { grep ^SPEC "$o/native.log" | head -5; return 1; }
  # the lifted C may differ from the CPU only in a form known.txt lists
  bad=$(unlisted "$o/native.log" "")
  [ -z "$bad" ] || { shown "$o/native.log" "$bad"; echo "x86: the lifted C differs from the CPU where known.txt does not say so: $(echo $bad)"; return 1; }
  # (with fewer states than the default, a rare difference may not be met: the list is not asked then)
  [ "$n" -lt 2000 ] || bad=$(gone "$o/native.log" "")
  [ -z "$bad" ] || { echo "x86: known.txt lists forms the lifted C agrees with the CPU in: $(echo $bad)"; return 1; }
  # the same lifted C built as an app's is (wasi-sdk, wasm32, rt/cpu.h on the real wasm_simd128.h), run in Node from
  # the same states (the same seed), against the same CPU
  if [ -x "$w/bin/clang" ] && command -v node > /dev/null; then
    "$w/bin/clang" --target=wasm32-wasip1 -mbulk-memory -msimd128 -mnontrapping-fptoint -msign-ext -mllvm -wasm-enable-sjlj -O2 -fno-strict-aliasing \
      -ffreestanding -Wno-everything -I "$R/rt" -I "$H" -DLIFTED="\"$o/forms.c\"" -DGLUE="\"$o/glue.h\"" -o "$o/wasm.wasm" "$H/wasm.c" -lsetjmp || return 1
    "$o/native" runs "$n" "${seed:-0}" | node --no-warnings "$H/wasm.mjs" "$o/wasm.wasm" | "$o/native" random "$n" "${seed:-0}" /dev/stdin > "$o/wasm.log"; s="${PIPESTATUS[*]}"
    # (random's 1 is the specification's difference, which the run above has already ruled out)
    [ "$s" = "0 0 0" ] || { echo "x86: the run as wasm stopped (native runs, node, native random: $s)"; return 1; }
    echo "x86: as wasm${seed:+ from seed $seed}, $(tail -1 "$o/wasm.log" | sed 's/^native: //')"
    bad=$(unlisted "$o/wasm.log" wasm)
    [ -z "$bad" ] || { shown "$o/wasm.log" "$bad"; echo "x86: the lifted C as wasm differs from the CPU where known.txt does not say so: $(echo $bad)"; return 1; }
    [ "$n" -lt 2000 ] || bad=$(gone "$o/wasm.log" wasm)
    [ -z "$bad" ] || { echo "x86: known.txt lists forms the lifted C as wasm agrees with the CPU in: $(echo $bad)"; return 1; }
  else
    echo "x86: the lifted C not run as wasm: no wasi-sdk in $w (tools/setup-toolchain.sh wasi) or no node"
  fi
}

# (the out folder as an absolute path: the compiler includes the lifted C by its name)
abs() { mkdir -p "$1" && (cd "$1" && pwd); }
case ${1:-} in
  can) can ;;
  stub) [ $# = 2 ] || exit 2; mkdir -p "$2" && stub "$2" ;;
  lift) [ $# = 2 ] || { echo "usage: native.sh lift <out>" >&2; exit 2; }; lift "$(abs "$2")" ;;
  test) [ $# = 2 ] || { echo "usage: native.sh test <out>" >&2; exit 2; }; test_ "$(abs "$2")" ;;
  *) echo "usage: native.sh can | lift <out> | test <out>" >&2; exit 2 ;;
esac
