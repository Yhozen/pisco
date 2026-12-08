#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tools/proofs/x86/seq.sh: seq.py's random functions (sequences of gen.py's forms, with branches and loops) assembled,
# lifted under each of the lifter's configurations, and run on this machine's CPU against the lifted C, built for
# this machine and as wasm. Used by tests/run.sh insnseq.
#
#   seq.sh can                 says in one line why it cannot run here, and exits 1; else nothing, 0
#   seq.sh test <out>          PROOFS_SEQ_COUNT (200) functions from PROOFS_SEQ_SEED (1), and seq.py's fixed cases,
#                              each from PROOFS_SEQ_STATES (100) states. Lifted with the lifter's defaults, with
#                              LIFTER_AGAIN=0, LIFTER_LOCAL_REGS=1 (and AGAIN=0, without which no loop has local
#                              registers), LIFTER_LOCAL_REGS=all, and all with AGAIN=0; a configuration whose C is
#                              the same as one before is not built again. Prints a line per build, the first
#                              differences, and a last line for all. Exit status 1 when the lifted C differs from
#                              the CPU in any function (a difference in NaNs' bits only is counted, not a failure)
#   seq.sh min <out> <function> <config> [wasm]   the fewest lines of the function (from the same seed and count)
#                              that still differ, from the states it had: lines left out in turn while the rest
#                              still differ, each try `seq.sh one` (assembled, lifted, built and run alone)
#
# Needs what native.sh needs (x86-64 with AVX2, GNU as and ld, objcopy, python3, clang, the built lifter); for the
# wasm runs, wasi-sdk and node, else it says so in one line.
set -uo pipefail
R=$(cd "$(dirname "$0")/../../.." && pwd)
H=$R/tools/proofs/x86
lifter=${PROOFS_LIFTER:-$R/target/release/lifter}   # (another lifter binary: a hunt over many seeds while the lifter is rebuilt)
w=${WASI_SDK:-$HOME/tools/wasi-sdk-34.0-x86_64-linux}
CONFIGS=("default:" "again0:LIFTER_AGAIN=0" "local1:LIFTER_LOCAL_REGS=1 LIFTER_AGAIN=0" "localall:LIFTER_LOCAL_REGS=all" "localall0:LIFTER_LOCAL_REGS=all LIFTER_AGAIN=0")

can() { "$H/native.sh" can; }
haswasm() { [ -x "$w/bin/clang" ] && command -v node > /dev/null; }

# asm <out> [cases file]: seq.s and its program, glue.h
asm_() {
  local o=$1
  python3 "$H/seq.py" asm "${PROOFS_SEQ_SEED:-1}" "${PROOFS_SEQ_COUNT:-200}" "$o/seq.s" ${2:-} || return 1
  as -o "$o/seq.o" "$o/seq.s" && ld -static -o "$o/seq.elf" "$o/seq.o" && nm "$o/seq.elf" > "$o/seq.nm" && objcopy -L _start "$o/seq.o" "$o/seq-native.o" || return 1
  python3 "$H/seq.py" glue "$o/seq.s.meta" "$o/seq.nm" "$o/glue.h" && "$H/native.sh" stub "$o/stub"
}

# build <out> <config>: the config's lifted C, built for this machine (<out>/<config>) and as wasm (<config>.wasm)
build() {
  local o=$1 c=$2
  clang -O1 -w -I "$o/stub" -I "$R/rt" -I "$H" -DLIFTED="\"$o/$c.c\"" -DGLUE="\"$o/glue.h\"" -o "$o/$c" "$H/seq.c" "$H/call.s" "$o/seq-native.o" -lm || return 1
  if haswasm; then
    "$w/bin/clang" --target=wasm32-wasip1 -mbulk-memory -msimd128 -mnontrapping-fptoint -msign-ext -mllvm -wasm-enable-sjlj -O2 -fno-strict-aliasing \
      -ffreestanding -Wno-everything -I "$R/rt" -I "$H" -DLIFTED="\"$o/$c.c\"" -DGLUE="\"$o/glue.h\"" -o "$o/$c.wasm" "$H/wasm.c" -lsetjmp || return 1
  fi
}

# run <out> <config> <states>: the build for this machine, then as wasm, each with its line and its first differences
# (<config>.log, <config>.wasm.log); status 1 when either differs, 2 when a run stopped
run() {
  local o=$1 c=$2 n=$3 s rc=0 env
  env=$(printf '%s\n' "${CONFIGS[@]}" | sed -n "s/^$c://p")
  "$o/$c" random "$n" > "$o/$c.log"; s=$?
  [ $s -le 1 ] || { echo "seq: the run of $c stopped ($s)"; grep -A12 "^FAULT" "$o/$c.log" | head; return 2; }
  rc=$s
  echo "seq: $c (${env:-the defaults}): on this CPU, $(tail -1 "$o/$c.log" | sed 's/^seq: //')"
  grep -A12 "^SEQ" "$o/$c.log" | grep -v "^seq:" | head -24
  haswasm || return $rc
  # (a loop that runs on here runs on as wasm too, where nothing stops one run alone)
  if grep -q "runs on" "$o/$c.log"; then echo "seq: $c: not run as wasm: a loop runs on"; return 1; fi
  "$o/$c" runs "$n" 0 | timeout 300 node --no-warnings "$H/wasm.mjs" "$o/$c.wasm" | "$o/$c" random "$n" 0 /dev/stdin > "$o/$c.wasm.log"; s="${PIPESTATUS[*]}"
  case $s in "0 0 0") ;; "0 0 1") rc=1 ;; *) echo "seq: the run of $c as wasm stopped (seq runs, node, seq random: $s)"; return 2 ;; esac
  echo "seq: $c: as wasm, $(tail -1 "$o/$c.wasm.log" | sed 's/^seq: //')"
  grep -A12 "^SEQ" "$o/$c.wasm.log" | grep -v "^seq:" | head -24
  return $rc
}

test_() {
  local o=$1 n=${PROOFS_SEQ_STATES:-100} c env k rc=0 seen=() names=() pids=()
  asm_ "$o" || return 1
  # the lifts, one per configuration; the same C as a configuration before is not built again
  for k in "${CONFIGS[@]}"; do
    c=${k%%:*}; env=${k#*:}
    env $env "$lifter" "$o/seq.elf" "$o/$c.c" > "$o/$c.lift.log" 2>&1 || { tail -3 "$o/$c.lift.log"; return 1; }
    grep -q "not lifted yet, in the other functions: 0 instructions" "$o/$c.lift.log" || { echo "seq: the lifter left instructions unlifted, see $o/$c.lift.log"; return 1; }
    local same=""
    for s in "${seen[@]}"; do cmp -s "$o/$s.c" "$o/$c.c" && same=$s && break; done
    if [ -n "$same" ]; then echo "seq: $c (${env:-the defaults}): the same C as $same"; continue; fi
    seen+=("$c"); names+=("$c")
  done
  # (the builds in parallel: clang on one file is one core)
  for c in "${names[@]}"; do build "$o" "$c" > "$o/$c.build.log" 2>&1 & pids+=($!); done
  for k in "${!pids[@]}"; do wait "${pids[$k]}" || { tail -5 "$o/${names[$k]}.build.log"; return 1; }; done
  for c in "${names[@]}"; do
    run "$o" "$c" "$n"; s=$?
    [ $s -le 1 ] || return 1
    [ $s = 0 ] || rc=1
  done
  haswasm || echo "seq: the lifted C not run as wasm: no wasi-sdk in $w (tools/setup-toolchain.sh wasi) or no node"
  # the step's line: what ran, and how it came out
  local nf ni nan
  nf=$(sed -n 's/^seq: \([0-9]*\) functions (\([0-9]*\) instructions).*/\1 functions (\2 instructions)/p' "$o/default.log")
  nan=$(cat "$o"/*.log 2>/dev/null | grep -c "^NAN")
  echo "seq: $nf from seed ${PROOFS_SEQ_SEED:-1}, $n states each, ${#names[@]} lifts$(haswasm && echo ', each built for this machine and as wasm'):" \
    "$([ $rc = 0 ] && echo "the lifted C agrees with the CPU" || echo "the lifted C DIFFERS from the CPU, above")$([ "$nan" = 0 ] || echo "; in NaNs' bits only: $nan functions, counted per build")"
  return $rc
}

# min <out> <function> <config> [wasm]: delta debugging on the function's lines, in a folder of its own
min_() {
  local o=$1 f=$2 c=$3 wasm=${4:-}
  local env; env=$(printf '%s\n' "${CONFIGS[@]}" | sed -n "s/^$c://p")
  python3 "$H/seq.py" show "${PROOFS_SEQ_SEED:-1}" "${PROOFS_SEQ_COUNT:-200}" "$f" | grep -v '^#' > "$o/min.txt" || return 1
  [ -s "$o/min.txt" ] || { echo "seq: no function $f"; return 1; }
  # (try <lines file>: 0 when that function still differs, lifted under the configuration)
  PROOFS_SEQ_K=${PROOFS_SEQ_K:-$(python3 "$H/seq.py" index "$f")} SEQ_SH=$0 SEQ_ENV="$env" SEQ_WASM=$wasm SEQ_OUT=$o/min python3 "$H/seq.py" min "$o/min.txt"
}

# one <dir> <lines file> <states>: the lines as the one function (a case), lifted under $SEQ_ENV, run; 0 when it differs
one() {
  local d=$1 n=$3
  mkdir -p "$d"
  PROOFS_SEQ_COUNT=0 asm_ "$d" "$2" > /dev/null 2>&1 || return 2
  env $SEQ_ENV "$lifter" "$d/seq.elf" "$d/one.c" > /dev/null 2>&1 || return 2
  if [ -n "${SEQ_WASM:-}" ]; then build "$d" one > /dev/null 2>&1 || return 2; else
    clang -O1 -w -I "$d/stub" -I "$R/rt" -I "$H" -DLIFTED="\"$d/one.c\"" -DGLUE="\"$d/glue.h\"" -o "$d/one" "$H/seq.c" "$H/call.s" "$d/seq-native.o" -lm > /dev/null 2>&1 || return 2; fi
  if [ -n "${SEQ_WASM:-}" ]; then
    "$d/one" runs "$n" 0 | node --no-warnings "$H/wasm.mjs" "$d/one.wasm" | "$d/one" random "$n" 0 /dev/stdin > "$d/one.log"
  else "$d/one" random "$n" > "$d/one.log"; fi
  # (a difference that is a loop running on, once its counter is gone, or a fault, is no difference here)
  grep -q "^SEQ" "$d/one.log" && ! grep -q "runs on\|^FAULT" "$d/one.log"
}

abs() { mkdir -p "$1" && (cd "$1" && pwd); }
case ${1:-} in
  can) can ;;
  test) [ $# = 2 ] || { echo "usage: seq.sh test <out>" >&2; exit 2; }; test_ "$(abs "$2")" ;;
  min) [ $# -ge 4 ] || { echo "usage: seq.sh min <out> <function> <config> [wasm]" >&2; exit 2; }; min_ "$(abs "$2")" "$3" "$4" "${5:-}" ;;
  one) one "$2" "$3" "${4:-${PROOFS_SEQ_STATES:-100}}" ;;
  *) echo "usage: seq.sh can | test <out> | min <out> <function> <config> [wasm]" >&2; exit 2 ;;
esac
