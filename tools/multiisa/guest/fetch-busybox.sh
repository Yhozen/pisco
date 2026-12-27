#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 Gabriel Perez <gabriel@garox.org>
# Alpine's busybox-static 1.37.0-r35 (the version unkernel's base uses for
# aarch64) for x86_64 and riscv64: the same real-world program in every ISA
# of the guest. Pinned by sha256; extracted to $OUT/<isa>/busybox.
#   OUT=dir tools/multiisa/guest/fetch-busybox.sh
set -eu
OUT=${OUT:?}
ver=1.37.0-r35
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
for pin in "x86_64 c20eb385b7b283b15141ffbe78c9bbe8684a6fda9c4a28f0c0a9052e1c46d8da" \
	"riscv64 70a8a7a927976879ee5cafed5c87c3b8b70aa9e6f229be16a304e81d7f24d79d"; do
	set -- $pin
	[ -f "$OUT/$1/busybox" ] && continue
	curl -fsSLo "$tmp/$1.apk" "https://dl-cdn.alpinelinux.org/alpine/v3.24/main/$1/busybox-static-$ver.apk"
	echo "$2  $tmp/$1.apk" | sha256sum -c --quiet
	mkdir -p "$OUT/$1" "$tmp/$1"
	tar -xzf "$tmp/$1.apk" -C "$tmp/$1" bin/busybox.static 2>/dev/null
	install -m 755 "$tmp/$1/bin/busybox.static" "$OUT/$1/busybox"
	echo "$OUT/$1/busybox: busybox $ver ($1)"
done
