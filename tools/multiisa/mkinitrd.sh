#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 Gabriel Perez <gabriel@garox.org>
# The demo's initramfs: unkernel's base.cpio with a second newc archive
# appended (the kernel unpacks both): the guest programs of every ISA,
# file(1) and the bench script.
#   GUEST=dir UNKERNEL=checkout OUT=file.cpio tools/multiisa/mkinitrd.sh
set -eu
here=$(cd "$(dirname "$0")" && pwd)
GUEST=${GUEST:?} UNKERNEL=${UNKERNEL:?} OUT=${OUT:?}
root=$(mktemp -d)
trap 'rm -rf "$root"' EXIT
mkdir -p "$root/usr/bin" "$root/usr/share/misc"
for a in x86_64 aarch64 riscv64; do
	mkdir -p "$root/opt/multiisa/$a"
	cp "$GUEST/$a/isa" "$GUEST/$a/coremark" "$root/opt/multiisa/$a/"
	ln -s "/opt/multiisa/$a/isa" "$root/usr/bin/isa-$a"
	ln -s "/opt/multiisa/$a/coremark" "$root/usr/bin/coremark-$a"
done
cp "$GUEST/file/file" "$root/usr/bin/file"
cp "$GUEST/file/magic.mgc" "$root/usr/share/misc/magic.mgc"
install -m 755 "$here/guest/bench" "$root/usr/bin/bench"
python3 "$UNKERNEL/guest/tools/mkcpio.py" "$root" "$OUT.extra"
cat "$UNKERNEL/vendor/build/initramfs/base.cpio" "$OUT.extra" > "$OUT"
rm -f "$OUT.extra"
echo "$OUT: $(wc -c < "$OUT") bytes"
