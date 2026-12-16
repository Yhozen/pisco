#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/a64hle/run.sh: fixtures/a64copy (big copies and fills through ldp/stp loops of q registers, the way
# libsystem_platform's memmove and memset do them) built for aarch64 Linux and lifted twice, as it is and with
# LIFTER_A64_HLE naming its two routines memcpy and memset, both compiled for this machine with
# tools/perf/a64/aotrt.c: the checksums (an FNV-1a hash of both 1 MB buffers after 300 rounds) must be the same, and
# the one the same C gives built for this machine. Needs clang with its AArch64 target, ld.lld, nm and the built lifter
set -uo pipefail
R=$(cd "$(dirname "$0")/../.." && pwd); F=$R/fixtures/a64copy; o=$(mktemp -d); trap 'rm -rf "$o"' EXIT
L=${LIFTER:-$R/target/release/lifter}
A="-target aarch64-linux-gnu -O2 -ffreestanding -fno-builtin -fno-stack-protector -fno-pic -mno-outline-atomics -march=armv8-a"
clang $A -c "$F/copy.c" -o "$o/copy.o" && clang $A -c "$F/copy.S" -o "$o/S.o" && ld.lld -static -e work -o "$o/copy.a64" "$o/copy.o" "$o/S.o" || exit 1
nm "$o/copy.a64" | awk '$3 == "cpy" { print $1, "memcpy" } $3 == "fill" { print $1, "memset" }' > "$o/hle.txt"
[ "$(wc -l < "$o/hle.txt")" = 2 ] || { echo "a64hle: cpy and fill not found in the binary's symbols"; exit 1; }
mkdir "$o/plain" "$o/hle" && "$L" "$o/copy.a64" "$o/plain/copy.c" > "$o/lift.txt" 2>&1 && LIFTER_A64_HLE="$o/hle.txt" "$L" "$o/copy.a64" "$o/hle/copy.c" >> "$o/lift.txt" 2>&1 || { cat "$o/lift.txt"; exit 1; }
grep -q 'A_HLE_memcpy' "$o"/hle/copy_*.c && grep -q 'A_HLE_memset' "$o"/hle/copy_*.c || { echo "a64hle: the lift does not call A_HLE_memcpy and A_HLE_memset"; exit 1; }
for v in plain hle; do clang -O2 -I"$R/rt" -I"$o/$v" -w -o "$o/$v.bin" "$R/tools/perf/a64/aotrt.c" "$o/$v"/copy*.c -lm || exit 1; done
# the same C for this machine, its two routines as plain loops
cat > "$o/host.c" <<'EOC'
#include <stdio.h>
#include <stdlib.h>
typedef unsigned long long u64;
void *cpy(void *d, const void *s, u64 n) { unsigned char *a = d; const unsigned char *b = s; while (n--) *a++ = *b++; return d; }
void *fill(void *d, int c, u64 n) { unsigned char *a = d; while (n--) *a++ = (unsigned char)c; return d; }
u64 work(u64 rounds);
int main(int argc, char **argv) { printf("%s %016llx\n", argv[1], work(atoi(argv[1]))); }
EOC
clang -O2 -fno-builtin -o "$o/host" "$o/host.c" "$F/copy.c" -w || exit 1
h=$("$o/host" 300); p=$("$o/plain.bin" 300); e=$("$o/hle.bin" 300)
if [ "${h%% *} ${h#* }" != "$(echo "$p" | awk '{print $1, $2}')" ] || [ "$(echo "$p" | awk '{print $1, $2}')" != "$(echo "$e" | awk '{print $1, $2}')" ]; then
  echo "a64hle: host, lifted and lifted with HLE differ:"; echo "$h"; echo "$p"; echo "$e"; exit 1
fi
echo "300 rounds: the host's checksum, lifted ($(echo "$p" | awk '{print $3, $4}')) and with memcpy and memset by the host ($(echo "$e" | awk '{print $3, $4}'))"
