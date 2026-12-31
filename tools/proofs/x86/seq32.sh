#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tools/proofs/x86/seq32.sh: seq32.py's random 32-bit functions (gen32.py's integer forms and the games' x87 code,
# with branches and loops) assembled as a PE32 and the same bytes as an LE, lifted under the lifter's configurations
# that apply to 32-bit code, and run on this machine's CPU in 32-bit mode against the lifted C, built for this
# machine and as wasm. Used by tests/run.sh insnseq32.
#
#   seq32.sh can               says in one line why it cannot run here, and exits 1; else nothing, 0
#   seq32.sh test <out>        PROOFS_SEQ_COUNT (150) functions from PROOFS_SEQ_SEED (1), and seq32.py's fixed cases,
#                              each from PROOFS_SEQ_STATES (60) states. The PE32 lifted with the lifter's defaults,
#                              with LIFTER_AGAIN=0 and with LIFTER_PART_BYTES=256 (each function's body cut into
#                              parts); the LE with the defaults and AGAIN=0; a lift whose C is the same as one before
#                              is not built again. Then known32seq.txt's cases, each of which must still differ.
#                              Prints a line per build, the first differences, and a last line. Exit status 1 when
#                              the lifted C differs from the CPU in any function (or a known case agrees), 2 when a
#                              run leaves seq32.py's model (its fault, not the lifter's)
#   seq32.sh min <out> <function> <program>:<config> [wasm]   the fewest units of the function (from the same seed
#                              and count) that still differ, from the states it had: units left out in turn while the
#                              rest still differ and stay within seq32.py's analysis; each try `seq32.sh one`
#
# Needs what native32.sh needs (x86-64 that runs 32-bit code, clang and lld-link, objcopy, python3, the built
# lifter); for the wasm runs, wasi-sdk and node, else it says so in one line.
set -uo pipefail
R=$(cd "$(dirname "$0")/../../.." && pwd)
H=$R/tools/proofs/x86
lifter=${PROOFS_LIFTER:-$R/target/release/lifter}
w=${WASI_SDK:-$HOME/tools/wasi-sdk-34.0-x86_64-linux}
# <program>:<config>:<environment>. LIFTER_LOCAL_REGS is the ELF's alone, the parts the PE's
CONFIGS=("win:default:" "win:again0:LIFTER_AGAIN=0" "win:parts:LIFTER_PART_BYTES=256" "dos:default:" "dos:again0:LIFTER_AGAIN=0")
JOBS=${PROOFS_SEQ_JOBS:-3}

can() { "$H/native32.sh" can; }
haswasm() { [ -x "$w/bin/clang" ] && command -v node > /dev/null; }

# asm <out> [cases file]: the program as a PE32 (win.exe) and an LE (dos.exe), its code (seq32.bin), glue.h
asm_() {
  local o=$1
  mkdir -p "$o/stub"
  python3 "$H/seq32.py" asm "${PROOFS_SEQ_SEED:-1}" "${PROOFS_SEQ_COUNT:-150}" "$o/seq32.s" ${2:-} || return 1
  clang --target=i686-pc-windows-msvc -c -o "$o/seq32.obj" "$o/seq32.s" || return 1
  lld-link /nologo /out:"$o/win.exe" /entry:start /subsystem:console /nodefaultlib /safeseh:no /base:0x20000000 /map:"$o/seq32.map" "$o/seq32.obj" || return 1
  objcopy -O binary -j .text "$o/win.exe" "$o/seq32.bin" && python3 "$H/gen32.py" le "$o/seq32.bin" "$o/dos.exe" "$o/seq32.map" || return 1
  python3 "$H/seq32.py" glue "$o/seq32.s.meta" "$o/seq32.map" "$o/glue.h" || return 1
  # (rt/cpu.h's wasm_simd128.h names, declared, as native32.sh does)
  { echo "typedef struct { unsigned long long q_[2]; } v128_t;"
    grep -oh "wasm_[a-z0-9]*_[a-z0-9_]*" "$R/rt/cpu.h" "$R/rt/avx.h" | sort -u | while read -r f; do
      case $f in *_bitmask|*_extract_lane) echo "unsigned $f();";; *) echo "v128_t $f();";; esac; done; } > "$o/stub/wasm_simd128.h"
}

# lift <out> <program> <config> <environment>: <program>-<config>.c
lift() {
  local o=$1 p=$2 c=$3 env=$4
  env $env "$lifter" "$o/$p.exe" "$o/$p-$c.c" > "$o/$p-$c.lift.log" 2>&1 || { tail -3 "$o/$p-$c.lift.log"; return 1; }
  grep -q "^not lifted, each stops the app if reached: 0 instructions" "$o/$p-$c.lift.log" || { echo "seq32: the lifter left instructions unlifted, see $o/$p-$c.lift.log"; return 1; }
}

# build <out> <program>-<config> [native|wasm|both]: for this machine (<out>/<b>) and as wasm (<b>.wasm), as native32.sh builds
build() {
  local o=$1 b=$2 what=${3:-both} dos= mem= limits
  case $b in dos-*) dos="-DGUEST_DOS=1 -DDOS_RING=3"; mem=,--initial-memory=545259520,--max-memory=545259520 ;; esac
  if [ "$what" != wasm ]; then
    clang -O1 -w -no-pie $dos -DGUEST_BITS=32 -I "$o/stub" -I "$R/rt" -I "$H" -DLIFTED="\"$o/$b.c\"" -DGLUE="\"$o/glue.h\"" \
      -DTEXT_BIN="\"$o/seq32.bin\"" -DTEXT_AT=0x20001000u -o "$o/$b" "$H/seq32.c" "$H/call32.s" -lm || return 1
  fi
  if [ "$what" != native ] && haswasm; then
    limits=$(for l in memdep-block-scan-limit=2000 memdep-block-number-limit=5000 dse-memoryssa-scanlimit=2000 dse-memoryssa-walklimit=1000 \
      dse-memoryssa-defs-per-block-limit=50000 earlycse-mssa-optimization-cap=5000; do echo -n " -mllvm -$l"; done)
    "$w/bin/clang" --target=wasm32-wasip1-threads -matomics -mbulk-memory -msimd128 -mnontrapping-fptoint -msign-ext -mllvm -wasm-enable-sjlj -O2 \
      -fno-strict-aliasing -Wno-everything $limits -I "$R/rt" -I "$H" -DGUEST_BITS=32 $dos ${dos:+-fno-delete-null-pointer-checks} -DGLUE="\"$o/glue.h\"" \
      -mexec-model=reactor -Wl,--no-stack-first,--global-base=2097152,--shared-memory,--export=__stack_pointer$mem -o "$o/$b.wasm" "$o/$b.c" "$H/seq32w.c" -lsetjmp || return 1
  fi
}

# run <out> <program>-<config> <states> <environment>: on this CPU, then as wasm, each with its line and first
# differences (<b>.log, <b>.wasm.log); status 1 when either differs, 2 when a run left the model
run() {
  local o=$1 b=$2 n=$3 env=$4 s rc=0
  "$o/$b" random "$n" > "$o/$b.log"; s=$?
  [ $s = 3 ] && { echo "skip  insnseq32: $(tail -1 "$o/$b.log" | sed 's/^seq32: //')"; return 3; }
  [ $s -le 1 ] || { echo "seq32: $b: $(tail -1 "$o/$b.log" | sed 's/^seq32: //')"; grep -A3 "^FAULT\|^MODEL" "$o/$b.log" | head -8; return 2; }
  rc=$s
  echo "seq32: $b (${env:-the defaults}): on this CPU, $(tail -1 "$o/$b.log" | sed 's/^seq32: //')"
  grep -A14 "^SEQ" "$o/$b.log" | grep -v "^seq32:" | head -30
  haswasm || return $rc
  if grep -q "runs on" "$o/$b.log"; then echo "seq32: $b: not run as wasm: a loop runs on"; return 1; fi
  "$o/$b" runs "$n" 0 | timeout 300 node --no-warnings "$H/wasm32.mjs" "$o/$b.wasm" | "$o/$b" random "$n" 0 /dev/stdin > "$o/$b.wasm.log"; s="${PIPESTATUS[*]}"
  case $s in "0 0 0") ;; "0 0 1") rc=1 ;; *) echo "seq32: the run of $b as wasm stopped (seq32 runs, node, seq32 random: $s)"; tail -3 "$o/$b.wasm.log"; return 2 ;; esac
  echo "seq32: $b: as wasm, $(tail -1 "$o/$b.wasm.log" | sed 's/^seq32: //')"
  grep -A14 "^SEQ" "$o/$b.wasm.log" | grep -v "^seq32:" | head -30
  return $rc
}

test_() {
  local o=$1 n=${PROOFS_SEQ_STATES:-60} k p c env b s rc=0 seen=() names=() envs=() pids=()
  asm_ "$o" || return 1
  for k in "${CONFIGS[@]}"; do
    p=${k%%:*}; c=${k#*:}; env=${c#*:}; c=${c%%:*}; b=$p-$c
    lift "$o" "$p" "$c" "$env" || return 1
    local same=""
    for s in "${seen[@]}"; do cmp -s "$o/$s.c" "$o/$b.c" && same=$s && break; done
    if [ -n "$same" ]; then echo "seq32: $b (${env:-the defaults}): the same C as $same"; continue; fi
    seen+=("$b"); names+=("$b"); envs+=("$env")
  done
  # (the builds JOBS at a time: clang on one file is one core)
  local jobs=()
  for b in "${names[@]}"; do jobs+=("$b native") ; haswasm && jobs+=("$b wasm"); done
  local i=0 j
  while [ $i -lt ${#jobs[@]} ]; do
    pids=()
    for ((j = i; j < i + JOBS && j < ${#jobs[@]}; j++)); do set -- ${jobs[$j]}; build "$o" "$1" "$2" > "$o/$1.$2.build.log" 2>&1 & pids+=($!); done
    for ((j = 0; j < ${#pids[@]}; j++)); do wait "${pids[$j]}" || { set -- ${jobs[$((i + j))]}; tail -5 "$o/$1.$2.build.log"; return 1; }; done
    i=$((i + JOBS))
  done
  for i in "${!names[@]}"; do
    run "$o" "${names[$i]}" "$n" "${envs[$i]}"; s=$?
    [ $s = 3 ] && return 0
    [ $s -le 1 ] || return 2
    [ $s = 0 ] || rc=1
  done
  haswasm || echo "seq32: the lifted C not run as wasm: no wasi-sdk in $w (tools/setup-toolchain.sh wasi) or no node"
  local nf known kc=0
  known=$(known_ "$o/known" "$n") || { echo "$known"; kc=1; known="the check of known32seq.txt fails, above"; }
  nf=$(sed -n 's/^seq32: \([0-9]*\) functions (\([0-9]*\) instructions).*/\1 functions (\2 instructions)/p' "$o/win-default.log")
  echo "seq32: $nf from seed ${PROOFS_SEQ_SEED:-1}, $n states each, ${#names[@]} lifts$(haswasm && echo ', each built for this machine and as wasm'):" \
    "$([ $rc = 0 ] && echo "the lifted C agrees with the CPU" || echo "the lifted C DIFFERS from the CPU, above")${known:+; $known}"
  [ $kc = 0 ] || rc=1
  return $rc
}

# known_ <out> <states>: known32seq.txt's cases, the PE32 lifted with the defaults, for this machine: each must still
# differ (one that agrees is fixed: take it off the list)
known_() {
  local o=$1 n=$2 missing count
  count=$(grep -c '^= ' "$H/known32seq.txt")
  [ "$count" -gt 0 ] || return 0
  mkdir -p "$o"
  PROOFS_SEQ_COUNT=0 asm_ "$o" "$H/known32seq.txt" > "$o/asm.log" 2>&1 || { echo "seq32: known32seq.txt's cases do not assemble: $(tail -1 "$o/asm.log")"; return 1; }
  lift "$o" win default "" > /dev/null || { echo "seq32: known32seq.txt's cases: the lift failed"; return 1; }
  build "$o" win-default native > "$o/build.log" 2>&1 || { echo "seq32: known32seq.txt's cases: the build failed, see $o/build.log"; return 1; }
  "$o/win-default" random "$n" > "$o/known.log"
  missing=$(sed -n 's/^= \([^ ]*\).*/c_\1/p' "$H/known32seq.txt" | grep -vxF -f <(sed -n 's/^SEQ \([^:]*\):.*/\1/p' "$o/known.log"; echo -))
  [ -z "$missing" ] || { echo "seq32: known32seq.txt lists differences the lifted C does not have: $(echo $missing) (take them off the list)"; return 1; }
  echo "known32seq.txt's $count case$([ "$count" = 1 ] || echo s) still differ$([ "$count" = 1 ] && echo s)"
}

# min <out> <function> <program>:<config> [wasm]: delta debugging on the function's units, in a folder of its own
min_() {
  local o=$1 f=$2 pc=$3 wasm=${4:-} env
  env=$(printf '%s\n' "${CONFIGS[@]}" | sed -n "s/^$pc://p")
  python3 "$H/seq32.py" show "${PROOFS_SEQ_SEED:-1}" "${PROOFS_SEQ_COUNT:-150}" "$f" | grep -v '^#' > "$o/min.txt" || return 1
  [ -s "$o/min.txt" ] || { echo "seq32: no function $f"; return 1; }
  PROOFS_SEQ_K=${PROOFS_SEQ_K:-$(python3 "$H/seq32.py" index "$f")} SEQ_SH=$0 SEQ_PROG=${pc%%:*} SEQ_ENV="$env" SEQ_WASM=$wasm SEQ_OUT=$o/min \
    python3 "$H/seq32.py" min "$o/min.txt"
}

# one <dir> <lines file> [states]: the function in the file alone (a case), lifted as $SEQ_PROG (win) under
# $SEQ_ENV, run; 0 when it differs
one() {
  local d=$1 n=${3:-${PROOFS_SEQ_STATES:-60}} p=${SEQ_PROG:-win}
  mkdir -p "$d"
  PROOFS_SEQ_COUNT=0 asm_ "$d" "$2" > /dev/null 2>&1 || return 2
  lift "$d" "$p" one "${SEQ_ENV:-}" > /dev/null 2>&1 || return 2
  if [ -n "${SEQ_WASM:-}" ]; then
    build "$d" "$p-one" both > /dev/null 2>&1 || return 2
    "$d/$p-one" runs "$n" 0 | node --no-warnings "$H/wasm32.mjs" "$d/$p-one.wasm" | "$d/$p-one" random "$n" 0 /dev/stdin > "$d/one.log"
  else
    build "$d" "$p-one" native > /dev/null 2>&1 || return 2
    "$d/$p-one" random "$n" > "$d/one.log"
  fi
  # (a loop that runs on, once its counter is gone, or a run outside the model is no difference here)
  grep -q "^SEQ" "$d/one.log" && ! grep -q "runs on\|^FAULT\|^MODEL" "$d/one.log"
}

abs() { mkdir -p "$1" && (cd "$1" && pwd); }
case ${1:-} in
  can) can ;;
  test) [ $# = 2 ] || { echo "usage: seq32.sh test <out>" >&2; exit 2; }; test_ "$(abs "$2")" ;;
  min) [ $# -ge 4 ] || { echo "usage: seq32.sh min <out> <function> <program>:<config> [wasm]" >&2; exit 2; }; min_ "$(abs "$2")" "$3" "$4" "${5:-}" ;;
  one) one "$(abs "$2")" "$3" "${4:-}" ;;
  *) echo "usage: seq32.sh can | test <out> | min <out> <function> <program>:<config> [wasm]" >&2; exit 2 ;;
esac
