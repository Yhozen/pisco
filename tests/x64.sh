#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/x64.sh: our x86-64 test programs on the fork of unkernel with an x86-64 front end (docs/research/x86-paths.md),
# each against the same program run here, natively (or fixtures/avx/expected.txt). tools/x64/setup.sh fetches the
# kernel and the SDK and builds the programs; each program runs in a guest of its own. Prints one line per program.
# KERNEL=<unkernel.wasm>: another build of the kernel (our fork's, tools/x64/build-kernel.sh) in place of the release.
set -uo pipefail
root=$(cd "$(dirname "$0")/.." && pwd); cd "$root"
X=out/x64-fork; C=$X/corpus; G=$X/got; rm -rf "$G"; mkdir -p "$G"
tools/x64/setup.sh "$X" > /dev/null || exit 1
K=${KERNEL:-$X/kernel/unkernel.wasm}; echo "kernel: $K ($(sha256sum "$K" | cut -c1-12))"
guest() { timeout "${2:-600}" node tools/x64/run.mjs "$X/sdk/package" "$K" --mount "$C:/c" -- "$1" 2>&1 | grep -v '^exit .*, boot .* ms, command .* ms$'; }
bad=0
check() {   # check <name> <guest output file> <expected file> [what]
  if cmp -s "$2" "$3"; then echo "ok    $1"
  else bad=$((bad + 1)); echo "FAIL  $1: $(diff "$3" "$2" | grep -c '^[<>]') lines differ (< the CPU, > the guest)"; diff "$3" "$2" | head -6 | sed 's/^/        /'; fi
}
# (hello: what it prints of its C library; the lines that name the machine differ by design)
(cd /tmp && "$root/$C/hello" a b 2>&1) | sed '/^uname:/,$d' > "$G/hello.cpu"
guest 'cd /tmp && /c/hello a b 2>&1' | sed '/^uname:/,$d' > "$G/hello.got"; check "linux-hello" "$G/hello.got" "$G/hello.cpu"
(cd /tmp && "$root/$C/proc" 2>&1) > "$G/proc.cpu"; guest 'cd /tmp && /c/proc' > "$G/proc.got"; check "linux-proc" "$G/proc.got" "$G/proc.cpu"
guest '/c/avx-each' > "$G/avx.got"; check "avx (120 checks; SIGILL where an instruction is missing)" "$G/avx.got" fixtures/avx/expected.txt
"$C/ssemem" > "$G/ssemem.cpu"; guest '/c/ssemem' > "$G/ssemem.got"; check "ssemem (a memory operand at the end of a mapping)" "$G/ssemem.got" "$G/ssemem.cpu"
"$C/float" 1024 8 2>&1 > "$G/float.cpu"; guest '/c/float 1024 8' > "$G/float.got"; check "float (bench.c's transform on 1024 vectors)" "$G/float.got" "$G/float.cpu"
"$C/fpscalar" > "$G/fpscalar.cpu"; guest '/c/fpscalar' > "$G/fpscalar.got"
check "fpscalar (scalar SSE float on edge values, results and MXCSR)" "$G/fpscalar.got" "$G/fpscalar.cpu"
"$C/intmem" > "$G/intmem.cpu"; guest '/c/intmem' > "$G/intmem.got"
check "intmem (memory operands, byte compares, rotates, immediate stores: results, flags, conditions)" "$G/intmem.got" "$G/intmem.cpu"
for k in 0 1 2 3 4; do   # (the checksums only: times differ)
  "$C/bench" $k | sed -E 's/  [0-9]+ ms  / /' > "$G/bench$k.cpu"; guest "/c/bench $k" 900 | sed -E 's/  [0-9]+ ms  / /' > "$G/bench$k.got"
  check "bench workload $k ($(sed -E 's/ checksum.*//' "$G/bench$k.cpu"))" "$G/bench$k.got" "$G/bench$k.cpu"
done
[ $bad = 0 ] && echo "x64: every program prints what it prints on the CPU" || { echo "x64: $bad programs differ"; exit 1; }
