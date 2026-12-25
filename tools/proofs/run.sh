#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tools/proofs/run.sh [leg...]: the proofs of docs/research/formal-verification.md. Default: x86 rv64 a64 lean rocq
# tla.
# A leg whose tool is missing is skipped in one line (tools/proofs/setup.sh installs them, outside the repository).
# Exit status 1 when a leg's result is not the one expected.
#
#   x86   crates/lifter and rt/cpu.h against Intel's manual, instruction by instruction, from bytes (x86/):
#         gen.py's integer test functions are assembled (as, ld), lifted by target/release/lifter as any program is,
#         and for each one CBMC proves that the C the lifter wrote, with the real rt/cpu.h, leaves every register and
#         flag as x86/x86spec.h says, from every state of the registers and flags. Before that the same bytes run on
#         this machine's CPU against x86spec.h (the proofs are only as good as that file) and the lifted C, 2,000
#         times each (x86/native.sh, which tests/run.sh insn runs alone). The forms that fail are run again alone for
#         the registers they fail from, and those on the CPU: out/proofs/x86/findings.txt. The forms known to fail
#         are in x86/known.txt (none since the six findings were fixed); the leg fails when the list is another one.
#         30 minutes on 4 cores. Needs CBMC, GNU as and ld for x86-64, python3, clang, the built lifter.
#   rv64  crates/lifter/src/rv64.rs (the RV64 front end) and rt/linux-rv64/rv64.h against the RISC-V manual, the same
#         way (rv64/): gen.py's forms (RV64IMAC integer, compressed forms at their fields' edges, loads, stores and
#         atomics) assembled by llvm-mc, lifted by lifter --rv64-one, run in Unicorn against rv64/rvspec.h and the
#         lifted C (rv64/check.sh), then proved by CBMC (rv64/prove.py). Needs CBMC, llvm-mc, clang, the built
#         lifter, and Unicorn's C library (PyPI's unicorn wheel; PROOFS_PYTHON names its python3).
#   a64   crates/lifter/src/a64.rs and rt/linux-a64/a64.h against the Arm ARM, the same way (a64/): gen.py's 1,403
#         integer, load, store and system forms are assembled (llvm-mc), each word lifted by `lifter --a64-one`, and
#         for each one but the 16 indirect branches (run only) CBMC proves that the lifted C leaves X0-X30, SP, NZCV,
#         the next pc and the memory as a64/a64spec.h says, from every state. Before that the same words run in
#         Unicorn (QEMU's AArch64 core; this host has no AArch64 CPU) against a64spec.h and the lifted C, 2,000 times
#         each, and so do a64/fpgen.py's 1,507 floating-point, vector and SIMD&FP load and store forms (not proved),
#         also as wasm (a64/check.sh, which tests/run.sh a64insn runs alone). The forms known to fail are in
#         a64/known.txt. Needs CBMC, llvm-mc, clang, the built lifter, and a python3 with unicorn for the run in
#         Unicorn (PROOFS_PYTHON); without unicorn the forms are proved, not run.
#   lean  lean/Pisco.lean: rt/cpu.h's flag formulas and the lifter's lazy conditions at 8, 16, 32 and 64 bits by
#         bit-blasting (bv_decide), and mulhu64 by an argument over the integers. Needs Lean 4.36.
#   rocq  rocq/Pisco.v: the lazy conditions for every width at once (lia), one formula at 8 bits by running all its
#         cases, and mulhu64 again. Needs Rocq 9.3 with its standard library.
#   tla   tla/GpuRing.tla: the GPU ring's writer (rt/gpu_ring.c) and reader (web/gpu/ring.js) as a model, checked
#         by TLC in four configurations: two must pass, and two must fail the way their .cfg says. Needs Java 11+.
#   smt   (not in the default) how long Z3, cvc5 and Lean's bv_decide take to prove mulhu for halves of 4, 6 and 8
#         bits (mulhu64 has halves of 32), 100 s each at most: the measure behind "the solvers do not finish it".
#
# The CBMC legs keep each run's answer by what CBMC reads (cache.py): the C prove() can reach, preprocessed, and the
# options. A run whose key was answered before (proved, or stopped at its limit) is not run again; a failure always is.
# Lean, Rocq and TLA run each time (they prove transcriptions of the C, which no key covers).
#
# PROOFS_TOOLS (~/tools/proofs)   PROOFS_JOBS (3: provers at once in x86; one takes up to 2.5 GB)
# PROOFS_HARD (120: seconds a multiplication's or a division's proof may take)   PROOFS_VECTORS (2000: on the CPU)
# PROOFS_CACHE (~/.cache/pisco-proofs; off: every run again)   PROOFS_RETRY (1: the runs stopped at their limit again)
# PROOFS_FRESH (1: an audit of the store: every run made, and a leg fails when an answer kept is not what it gives now)
set -uo pipefail
export PYTHONDONTWRITEBYTECODE=1   # (prove.py imports gen.py: no __pycache__ in the tree)
R=$(cd "$(dirname "$0")/../.." && pwd)
T=${PROOFS_TOOLS:-$HOME/tools/proofs}
O=$R/out/proofs
H=$R/tools/proofs

# fresh <out>: with PROOFS_FRESH=1, the kept answers a fresh run did not give (cache.py's audit)
fresh() { [ -s "$1/fresh-differs.txt" ] || return 0; echo "$(basename "$1"): answers kept that a fresh run does not give:"; sed 's/^/  /' "$1/fresh-differs.txt"; return 1; }

x86() {
  local cbmc=$T/cbmc/usr/bin/cbmc o=$O/x86 why
  [ -x "$cbmc" ] || { echo "skip  x86: no CBMC in $T (tools/proofs/setup.sh cbmc)"; return 0; }
  [ -x "$R/target/release/lifter" ] || { echo "skip  x86: no target/release/lifter (cargo build --release -p pisco-lifter)"; return 0; }
  { [ "$(uname -m)" = x86_64 ] && command -v as > /dev/null && command -v ld > /dev/null; } || { echo "skip  x86: it needs GNU as and ld on x86-64"; return 0; }
  mkdir -p "$o/logs"
  # the forms assembled and lifted, and run on the CPU first (x86/native.sh: what tests/run.sh insn runs alone)
  if why=$("$H/x86/native.sh" can); then "$H/x86/native.sh" test "$o" || return 1
  else rm -f "$o/native"; echo "x86: $why: x86spec.h is not checked against this CPU, and no counterexample is run on it"; "$H/x86/native.sh" lift "$o" || return 1; fi
  rm -f "$o/fresh-differs.txt"
  python3 "$H/x86/prove.py" "$o" "$cbmc" "${PROOFS_JOBS:-3}" "${PROOFS_HARD:-120}"
  local rc=$?; fresh "$o" || rc=1; return $rc
}

rv64() {
  local cbmc=$T/cbmc/usr/bin/cbmc o=$O/rv64 why
  [ -x "$cbmc" ] || { echo "skip  rv64: no CBMC in $T (tools/proofs/setup.sh cbmc)"; return 0; }
  why=$("$H/rv64/check.sh" can) || { echo "skip  rv64: $why"; return 0; }
  mkdir -p "$o/logs"
  # the forms assembled and lifted, and run in Unicorn first (rv64/check.sh: what tests/run.sh rv64insn runs alone)
  "$H/rv64/check.sh" test "$o" || return 1
  rm -f "$o/fresh-differs.txt"
  (cd "$H/rv64" && python3 prove.py "$o" "$cbmc" "${PROOFS_JOBS:-3}" "${PROOFS_HARD:-120}")
  local rc=$?; fresh "$o" || rc=1; return $rc
}

a64() {
  local cbmc=$T/cbmc/usr/bin/cbmc o=$O/a64 why
  [ -x "$cbmc" ] || { echo "skip  a64: no CBMC in $T (tools/proofs/setup.sh cbmc)"; return 0; }
  mkdir -p "$o/logs"
  if why=$("$H/a64/check.sh" can); then "$H/a64/check.sh" test "$o" || return 1
  else
    rm -f "$o/emu"; echo "a64: $why: a64spec.h is not checked against Unicorn, and no counterexample is run in it"
    command -v llvm-mc > /dev/null && command -v llvm-objcopy > /dev/null && [ -x "$R/target/release/lifter" ] || { echo "skip  a64: it needs llvm-mc, llvm-objcopy and the built lifter"; return 0; }
    "$H/a64/check.sh" lift "$o" || return 1
  fi
  rm -f "$o/fresh-differs.txt"
  python3 "$H/a64/prove.py" "$o" "$cbmc" "${PROOFS_JOBS:-3}" "${PROOFS_HARD:-120}"
  local rc=$?; fresh "$o" || rc=1; return $rc
}

lean() {
  local lean=$T/elan/bin/lean o=$O/lean t0=$SECONDS
  [ -x "$lean" ] || { echo "skip  lean: no Lean in $T (tools/proofs/setup.sh lean)"; return 0; }
  mkdir -p "$o"
  ELAN_HOME=$T/elan "$lean" "$H/lean/Pisco.lean" > "$o/Pisco.log" 2>&1 || { head -20 "$o/Pisco.log"; echo "lean: Pisco.lean does not check"; return 1; }
  if grep -q "sorryAx\|warning\|error" "$o/Pisco.log"; then head -20 "$o/Pisco.log"; echo "lean: Pisco.lean has a warning or a hole"; return 1; fi
  echo "lean: Pisco.lean checked, $(grep -c '^theorem' "$H/lean/Pisco.lean") theorems, $((SECONDS - t0)) s; mulhu64_spec rests on $(grep mulhu64_spec "$o/Pisco.log" | sed 's/.*axioms: //')"
}

rocq() {
  local rocq=$T/opam-root/rocq/bin/rocq o=$O/rocq t0=$SECONDS
  [ -x "$rocq" ] || { echo "skip  rocq: no Rocq in $T (tools/proofs/setup.sh rocq)"; return 0; }
  mkdir -p "$o" && cp "$H/rocq/Pisco.v" "$o/"   # (rocq writes its .vo next to the source)
  (cd "$o" && "$rocq" compile Pisco.v) > "$o/Pisco.log" 2>&1 || { head -20 "$o/Pisco.log"; echo "rocq: Pisco.v does not check"; return 1; }
  [ "$(grep -c "Closed under the global context" "$o/Pisco.log")" = 3 ] || { cat "$o/Pisco.log"; echo "rocq: a theorem of Pisco.v rests on an axiom"; return 1; }
  echo "rocq: Pisco.v checked, $(grep -c '^Theorem\|^Lemma' "$H/rocq/Pisco.v") theorems, $((SECONDS - t0)) s; no axiom"
}

# tlc <configuration> <what its log must say>
tlc() {
  local o=$O/tla t0=$SECONDS
  (cd "$o" && java -XX:+UseParallelGC -cp "$T/tla2tools.jar" tlc2.TLC -workers 1 -metadir "$o/$1.states" -config "$H/tla/$1.cfg" "$H/tla/GpuRing.tla") > "$o/$1.log" 2>&1
  rm -rf "$o/$1.states"
  grep -q "$2" "$o/$1.log" || { echo "tla: $1: TLC did not say \"$2\", see $o/$1.log"; return 1; }
  echo "tla: $1: $2 ($(grep -o '[0-9]* distinct states found' "$o/$1.log" | tail -1), $((SECONDS - t0)) s)"
}
tla() {
  [ -f "$T/tla2tools.jar" ] || { echo "skip  tla: no tla2tools.jar in $T (tools/proofs/setup.sh tla)"; return 0; }
  command -v java > /dev/null || { echo "skip  tla: TLC needs Java 11 or later"; return 0; }
  mkdir -p "$O/tla"; local rc=0
  tlc GpuRing "No error has been found" || rc=1
  tlc GpuRingClock "No error has been found" || rc=1
  tlc GpuRingForgotten "Deadlock reached" || rc=1
  tlc GpuRingBig "Temporal properties were violated" || rc=1
  return $rc
}

# timed <seconds> <command...>: its first line of output and how long it took
timed() { local limit=$1 t0 out; shift; t0=$(date +%s.%N); out=$(timeout "$limit" "$@" 2>&1 | head -1); printf '%s in %.1f s' "${out:-no answer}" "$(echo "$(date +%s.%N) $t0" | awk '{print $1 - $2}')"; }
smt() {
  local o=$O/smt h; mkdir -p "$o"
  for h in 4 6 8; do
    python3 "$H/smt/mulhu.py" $h > "$o/mulhu$h.smt2"
    if [ -x "$T/py/bin/z3" ]; then echo "smt: mulhu, halves of $h bits, Z3: $(PYTHONPATH=$T/py timed 100 "$T/py/bin/z3" "$o/mulhu$h.smt2")"; else echo "skip  smt: no Z3 in $T (tools/proofs/setup.sh smt)"; fi
    if [ -x "$T/cvc5/cvc5-Linux-x86_64-static/bin/cvc5" ]; then echo "smt: mulhu, halves of $h bits, cvc5: $(timed 100 "$T/cvc5/cvc5-Linux-x86_64-static/bin/cvc5" "$o/mulhu$h.smt2")"; else echo "skip  smt: no cvc5 in $T (tools/proofs/setup.sh smt)"; fi
    if [ -x "$T/elan/bin/lean" ]; then
      sed "s/HALF/$h/g; s/WIDE/$((4 * h))/g; s/FULL/$((2 * h))/g" "$H/smt/MulhuSat.lean.in" > "$o/MulhuSat$h.lean"
      echo "smt: mulhu, halves of $h bits, Lean's bv_decide: $(ELAN_HOME=$T/elan timed 130 "$T/elan/bin/lean" "$o/MulhuSat$h.lean" | cut -c1-120)"
    fi
  done
}

[ $# -gt 0 ] || set -- x86 rv64 a64 lean rocq tla
status=0
# the key first: what it must see and must not (a second, no prover)
case " $* " in *" x86 "*|*" rv64 "*|*" a64 "*) python3 "$H/cache.py" test || { echo "cache.py test: the key of the kept results is wrong"; exit 1; } ;; esac
for leg in "$@"; do
  case $leg in
    x86|rv64|a64|lean|rocq|tla|smt) $leg || status=1 ;;
    *) echo "run.sh: no leg $leg (x86 rv64 a64 lean rocq tla smt)" >&2; exit 2 ;;
  esac
done
exit $status
