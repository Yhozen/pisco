#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# fixtures/microvm-hello/build.sh <out dir>: the test kernel as <out dir>/hello (an ELF linked as Linux is, with a
# PVH note so QEMU boots it): with gcc and GNU ld on x86-64 Linux, else (a Mac) with the clang and ld.lld of
# llvm-mingw (MINGW; tools/setup-toolchain.sh mingw). build.sh can: says whether there is one of the two.
set -euo pipefail
if [ "$(uname -sm)" = "Linux x86_64" ] && command -v gcc > /dev/null; then cc=(gcc) ld=(ld)
else
  m=${MINGW:-$(ls -d "$HOME"/tools/llvm-mingw-* 2> /dev/null | tail -1 || true)}; cc=("$m/bin/clang" --target=x86_64-linux-gnu) ld=("$m/bin/ld.lld")
  [ -x "${cc[0]}" ] && [ -x "${ld[0]}" ] || { echo "the test kernel needs gcc for x86-64, or llvm-mingw's clang and ld.lld (tools/setup-toolchain.sh mingw)"; exit 1; }
fi
[ "${1:-}" != can ] || exit 0
here=$(cd "$(dirname "$0")" && pwd); out=$(mkdir -p "$1" && cd "$1" && pwd)
CF="-O2 -ffreestanding -fno-pic -fno-pie -mcmodel=kernel -mno-red-zone -mgeneral-regs-only -fno-stack-protector -fno-asynchronous-unwind-tables -fno-jump-tables -fno-builtin -ffile-prefix-map=$here=."
"${cc[@]}" $CF -c "$here/boot.S" -o "$out/boot.o"
"${cc[@]}" $CF -c "$here/hello.c" -o "$out/hello.o"
"${ld[@]}" -nostdlib -static -no-pie -z noexecstack -z max-page-size=4096 --build-id=none -T "$here/link.ld" "$out/boot.o" "$out/hello.o" -o "$out/hello"
echo "$out/hello"
