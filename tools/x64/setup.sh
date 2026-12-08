#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# setup.sh [out]: what tools/x64/run.mjs runs (docs/research/x86-paths.md), fetched into out (default out/x64-fork):
# kernel/unkernel.wasm, the x86-64 kernel of a fork of unkernel (its release, checked against the sha256 below);
# sdk/package, unkernel's own SDK from npm at the commit the fork is based on; corpus/, our test programs built
# static with musl (MUSL: tools/setup-toolchain.sh musl). Third-party builds, fetched, never in the repository.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd); root=$(cd "$here/../.." && pwd); out=${1:-$root/out/x64-fork}
FORK=JeremySu0818/unkernel; TAG=v0.2.0-261127-3b71fa5-x64.2
SHA=3ae536ee95485cfda66cff398067d81d4f65cdfe60fb9a22161f868314e551be
SDK=unkernel@0.2.0-261127-3b71fa5
mkdir -p "$out/kernel" "$out/sdk" "$out/corpus"
if [ ! -f "$out/kernel/unkernel.wasm" ]; then
  curl -fsSL -o "$out/kernel/unkernel.wasm" "https://github.com/$FORK/releases/download/$TAG/unkernel.wasm"
fi
echo "$SHA  $out/kernel/unkernel.wasm" | sha256sum -c - > /dev/null || { echo "the kernel is not the pinned one"; exit 1; }
[ -d "$out/sdk/package" ] || (cd "$out/sdk" && npm pack -s "$SDK" > /dev/null && tar xzf unkernel-*.tgz)
M=${MUSL:-$HOME/tools/musl-1.2.5}/bin/musl-gcc
# (gcc 11's headers name the BMI and-not __andn_u64)
"$M" -O1 -march=znver2 -static -no-pie '-D_andn_u64(a,b)=__andn_u64(a,b)' '-D_andn_u32(a,b)=__andn_u32(a,b)' \
  "$root/fixtures/avx/avx.c" -o "$out/corpus/avx" 2> /dev/null \
  || "$M" -O1 -march=znver2 -static -no-pie "$root/fixtures/avx/avx.c" -o "$out/corpus/avx"
"$M" -O2 -static "$root/tools/tabc-poc/bench.c" -o "$out/corpus/bench"
"$M" -O2 -static "$root/fixtures/linux-hello/hello.c" -o "$out/corpus/hello"
"$M" -O2 -static "$root/fixtures/linux-proc/proc.c" -o "$out/corpus/proc"
# (the reductions of what the corpus found, tools/x64/repro; and the AVX checks one by one, tools/x64/avx-each.sh)
for r in fnv float fpscalar; do "$M" -O2 -static "$here/repro/$r.c" -o "$out/corpus/$r"; done
"$M" -O1 -mavx2 -mfma -static "$here/repro/ssemem.c" -o "$out/corpus/ssemem"
"$M" -O2 -static -fno-strict-aliasing "$here/repro/intmem.c" -o "$out/corpus/intmem"
"$here/avx-each.sh" "$out/corpus/avx-each.c"
"$M" -O1 -march=znver2 -static -no-pie '-D_andn_u64(a,b)=__andn_u64(a,b)' '-D_andn_u32(a,b)=__andn_u32(a,b)' \
  "$out/corpus/avx-each.c" -o "$out/corpus/avx-each"
echo "$out: kernel, sdk and corpus ready"
