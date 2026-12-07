#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 Gabriel Perez <gabriel@garox.org>
# file(1) 5.46 (BSD-2-Clause, astron.com) built from source as a static
# riscv64 binary, so the guest can show what each program is, plus a small
# magic database (ELF, WebAssembly and scripts only; file -C from a host build of the
# same version). Output: $OUT/file/{file,magic.mgc}.
set -eu
OUT=${OUT:?}
V=5.46
SHA=c9cc77c7c560c543135edc555af609d5619dbef011997e988ce40a3d75d86088
SRC=${SRC:-$OUT/src}
mkdir -p "$SRC" "$OUT/file"
cd "$SRC"
[ -f file-$V.tar.gz ] || curl -sfLO https://astron.com/pub/file/file-$V.tar.gz
echo "$SHA  file-$V.tar.gz" | sha256sum -c - >/dev/null
[ -d file-$V ] || tar xzf file-$V.tar.gz
noz="--disable-shared --disable-zlib --disable-bzlib --disable-xzlib --disable-zstdlib --disable-lzlib --disable-libseccomp"
mkdir -p file-host file-rv
(cd file-host && [ -x src/file ] || { ../file-$V/configure $noz >/dev/null && make -j8 >/dev/null; })
(cd file-rv && [ -x src/file ] || { CC="${ZIG:-zig} cc -target riscv64-linux-musl" CFLAGS=-O2 LDFLAGS="-static -s" \
	../file-$V/configure --host=riscv64-linux-musl $noz --datadir=/usr/share >/dev/null &&
	make -j8 FILE_COMPILE="$SRC/file-host/src/file" >/dev/null 2>&1; })
rm -rf magic-small && mkdir -p magic-small/Magdir && cp file-$V/magic/Magdir/elf file-$V/magic/Magdir/commands file-$V/magic/Magdir/webassembly magic-small/Magdir/
(cd magic-small && "$SRC/file-host/src/file" -C -m Magdir && mv Magdir.mgc "$OUT/file/magic.mgc")
cp file-rv/src/file "$OUT/file/file"
