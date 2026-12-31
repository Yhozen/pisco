#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tools/proofs/x86/native32.sh: the forms of gen32.py, 32-bit code, lifted as a Windows program (PE32) and as a DOS
# program (LE) and run on this machine's CPU in 32-bit mode. Used by tests/run.sh insn32.
#
#   native32.sh can          says in one line why the test cannot run here, and exits 1; else nothing, 0
#   native32.sh lift <out>   gen32.py's test functions assembled (clang for i686-pc-windows-msvc, lld-link: a PE32 at
#                            0x20000000), the same bytes as an LE (gen32.py le), both lifted by target/release/lifter as
#                            any program is: <out>/win/forms.c, <out>/dos/forms.c, glue.h
#   native32.sh test <out>   lift, then <out>/native32-win and <out>/native32-dos (native32.c with the real rt/cpu.h)
#                            run each form's bytes on the CPU, through x86spec32.h and through the lifted C from
#                            PROOFS_VECTORS (2000) states each (registers and run32.h's memory window; PROOFS_SEED:
#                            another set of states than the fixed one, 0; `native32-win case <form> @<n> <seed>` makes
#                            one again); then, with wasi-sdk and Node, each program's lifted C again built for wasm32
#                            as an app's is (wasm32.c), from the same states against the same CPU. Prints a summary
#                            line for each. Exit status 1 when the specification differs from the CPU in any form, or
#                            the lifted C in a form with a kind known32.txt does not list for that program and build,
#                            by form or by class (or, from 2,000 states up, a line that names a form finds it agreeing)
#
# Needs x86-64 with a kernel that runs 32-bit code (IA32 emulation), clang and lld-link, objcopy, python3, and the
# built lifter; for the wasm runs, wasi-sdk (WASI_SDK, default ~/tools/wasi-sdk-34.0-x86_64-linux:
# tools/setup-toolchain.sh wasi) and node, else it says so in one line.
set -uo pipefail
R=$(cd "$(dirname "$0")/../../.." && pwd)
H=$R/tools/proofs/x86
lifter=$R/target/release/lifter

can() {
  [ "$(uname -m)" = x86_64 ] || { echo "it runs the forms on the CPU in 32-bit mode: it needs an x86-64 machine"; return 1; }
  command -v clang > /dev/null && command -v lld-link > /dev/null || { echo "no clang and lld-link (LLVM) to make a 32-bit Windows program"; return 1; }
  command -v objcopy > /dev/null || { echo "no objcopy"; return 1; }
  command -v python3 > /dev/null || { echo "no python3"; return 1; }
  [ -x "$lifter" ] || { echo "no target/release/lifter (cargo build --release -p pisco-lifter)"; return 1; }
}

lift() {
  local o=$1 kind
  mkdir -p "$o/stub" "$o/win" "$o/dos"
  python3 "$H/gen32.py" asm "$o/forms.s" && clang --target=i686-pc-windows-msvc -c -o "$o/forms.obj" "$o/forms.s" || return 1
  lld-link /nologo /out:"$o/win/forms.exe" /entry:start /subsystem:console /nodefaultlib /safeseh:no /base:0x20000000 /map:"$o/forms.map" "$o/forms.obj" || return 1
  objcopy -O binary -j .text "$o/win/forms.exe" "$o/forms.bin" && python3 "$H/gen32.py" le "$o/forms.bin" "$o/dos/forms.exe" "$o/forms.map" || return 1
  for kind in win dos; do
    "$lifter" "$o/$kind/forms.exe" "$o/$kind/forms.c" > "$o/$kind/lift.log" 2>&1 || { tail -3 "$o/$kind/lift.log"; return 1; }
    grep -q "^not lifted, each stops the app if reached: 0 instructions" "$o/$kind/lift.log" || { echo "x86-32: the lifter left instructions of the test functions unlifted, see $o/$kind/lift.log"; return 1; }
  done
  python3 "$H/gen32.py" glue "$o/forms.map" "$o/glue.h" || return 1
  # rt/cpu.h includes wasm_simd128.h, which only a compiler for wasm has: its names, declared (as native.sh)
  { echo "typedef struct { unsigned long long q_[2]; } v128_t;"
    grep -oh "wasm_[a-z0-9]*_[a-z0-9_]*" "$R/rt/cpu.h" "$R/rt/avx.h" | sort -u | while read -r f; do
      case $f in *_bitmask|*_extract_lane) echo "unsigned $f();";; *) echo "v128_t $f();";; esac; done; } > "$o/stub/wasm_simd128.h"
}

# known32.txt's lines for a program and a build (native or wasm; `*` for either), as "<form> <kind>"; a class line's
# form is `*`: that kind is allowed in every form
known() { sed 's/#.*//' "$H/known32.txt" | awk -v p="$1" -v b="$2" 'NF >= 4 && ($1 == p || $1 == "*") && ($2 == b || $2 == "*") { print $3 " " $4 }'; }
# the log's LIFTED lines as "<form> <kind>"
lifted() { grep ^LIFTED "$1" | sed 's/^LIFTED \([^ ]*\) \([a-z0-9]*\):.*/\1 \2/'; }
# unlisted <log> <program> <build>: the differences of the lifted C there that known32.txt does not list, by form or
# by class
unlisted() { lifted "$1" | awk -v known="$(known "$2" "$3")" 'BEGIN { n = split(known, l, "\n"); for (i = 1; i <= n; i++) k[l[i]] = 1 }
  !($0 in k) && !(("* " $2) in k)'; }
# gone <log> <program> <build>: the forms known32.txt lists by name there that do not differ so (take them off the
# list); a class line is not asked
gone() { known "$2" "$3" | grep -v '^\* ' | grep -vxF -f <(lifted "$1"; echo "-"); }
# check <log> <program> <build> <where> <as>: the summary line, then the differences against the list
check() {
  local bad
  echo "x86-32 ($2): $4${seed:+ from seed $seed}, $(tail -1 "$1" | sed 's/^native32: //')"
  grep "reached outside" "$1"
  bad=$(unlisted "$1" "$2" "$3")
  # (the LIFTED lines of those, first ones first: a line to run each again)
  [ -z "$bad" ] || { echo "x86-32 ($2): the lifted C$5 differs from the CPU where known32.txt does not say so: $(echo $bad)"
    grep -F -f <(echo "$bad" | awk '{ print "LIFTED " $1 " " $2 ":" }') "$1" | head -5; return 1; }
  # (with fewer states than the default, a rare difference may not be met: the list is not asked then)
  [ "${PROOFS_VECTORS:-2000}" -lt 2000 ] || bad=$(gone "$1" "$2" "$3")
  [ -z "$bad" ] || { echo "x86-32 ($2): known32.txt lists differences the lifted C$5 does not have: $(echo $bad)"; return 1; }
}

test_() {
  local o=$1 rc kind ok=0 dos n=${PROOFS_VECTORS:-2000} seed=${PROOFS_SEED:-} w=${WASI_SDK:-$HOME/tools/wasi-sdk-34.0-x86_64-linux} s mem limits wasm=1
  lift "$o" || return 1
  [ -x "$w/bin/clang" ] && command -v node > /dev/null || wasm=
  for kind in win dos; do
    dos=; [ $kind = dos ] && dos="-DGUEST_DOS=1 -DDOS_RING=3"
    # (no PIE: call32.s and the stack it runs 32-bit code on are below 4 GiB)
    clang -O1 -w -no-pie $dos -DGUEST_BITS=32 -I "$o/stub" -I "$R/rt" -I "$H" -DLIFTED="\"$o/$kind/forms.c\"" -DGLUE="\"$o/glue.h\"" \
      -DTEXT_BIN="\"$o/forms.bin\"" -DTEXT_AT=0x20001000u -o "$o/native32-$kind" "$H/native32.c" "$H/call32.s" -lm || return 1
    "$o/native32-$kind" random "$n" "${seed:-0}" > "$o/native32-$kind.log"; rc=$?
    [ $rc = 3 ] && { echo "skip  x86-32: $(tail -1 "$o/native32-$kind.log" | sed 's/^native32: //')"; return 0; }
    [ $rc = 0 ] || { echo "x86-32 ($kind): on this CPU, $(tail -1 "$o/native32-$kind.log" | sed 's/^native32: //')"; grep "^SPEC\|reached outside" "$o/native32-$kind.log" | head -5; ok=1; continue; }
    check "$o/native32-$kind.log" $kind native "on this CPU" "" || ok=1
    [ -n "$wasm" ] || continue
    # the same lifted C built as the app's is: build.rs's cflags for a 32-bit program (wasm32 with threads and
    # atomics, -O2, -fno-strict-aliasing, the memory analysis's limits, GUEST_BITS=32; GUEST_DOS and
    # -fno-delete-null-pointer-checks for the LE), its own translation unit; the data above the window. A DOS program's `ret` reads the byte at its return
    # address, the code's addresses at 512 MiB: the memory reaches there
    mem=; [ $kind = dos ] && mem=,--initial-memory=545259520,--max-memory=545259520
    limits=$(for l in memdep-block-scan-limit=2000 memdep-block-number-limit=5000 dse-memoryssa-scanlimit=2000 dse-memoryssa-walklimit=1000 \
      dse-memoryssa-defs-per-block-limit=50000 earlycse-mssa-optimization-cap=5000; do echo -n " -mllvm -$l"; done)
    "$w/bin/clang" --target=wasm32-wasip1-threads -matomics -mbulk-memory -msimd128 -mnontrapping-fptoint -msign-ext -mllvm -wasm-enable-sjlj -O2 \
      -fno-strict-aliasing -Wno-everything $limits -I "$R/rt" -I "$H" -DGUEST_BITS=32 $dos ${dos:+-fno-delete-null-pointer-checks} -DGLUE="\"$o/glue.h\"" \
      -mexec-model=reactor -Wl,--no-stack-first,--global-base=2097152,--shared-memory,--export=__stack_pointer$mem -o "$o/wasm32-$kind.wasm" "$o/$kind/forms.c" "$H/wasm32.c" -lsetjmp || return 1
    "$o/native32-$kind" runs "$n" "${seed:-0}" | node --no-warnings "$H/wasm32.mjs" "$o/wasm32-$kind.wasm" | "$o/native32-$kind" random "$n" "${seed:-0}" /dev/stdin > "$o/wasm32-$kind.log"; s="${PIPESTATUS[*]}"
    [ "$s" = "0 0 0" ] || { echo "x86-32 ($kind): the run as wasm stopped (native32 runs, node, native32 random: $s)"; ok=1; continue; }
    check "$o/wasm32-$kind.log" $kind wasm "as wasm" " as wasm" || ok=1
  done
  [ -n "$wasm" ] || echo "x86-32: the lifted C not run as wasm: no wasi-sdk in $w (tools/setup-toolchain.sh wasi) or no node"
  return $ok
}

abs() { mkdir -p "$1" && (cd "$1" && pwd); }
case ${1:-} in
  can) can ;;
  lift) [ $# = 2 ] || { echo "usage: native32.sh lift <out>" >&2; exit 2; }; lift "$(abs "$2")" ;;
  test) [ $# = 2 ] || { echo "usage: native32.sh test <out>" >&2; exit 2; }; test_ "$(abs "$2")" ;;
  *) echo "usage: native32.sh can | lift <out> | test <out>" >&2; exit 2 ;;
esac
