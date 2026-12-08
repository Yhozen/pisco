#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 Gabriel Perez <gabriel@garox.org>
# Alpine's busybox-static 1.37.0-r32 (the version unkernel's base uses for
# aarch64) for x86_64 and riscv64: the same real-world program in every ISA
# of the guest. Pinned by sha256; extracted to $OUT/<isa>/busybox.
#   OUT=dir tools/multiisa/guest/fetch-busybox.sh
set -eu
OUT=${OUT:?}
ver=1.37.0-r32
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
for pin in "x86_64 97273277973f6290d6fa1aaf1480d21bef04f5c6ed176517e83ba8ad7129881a" \
	"riscv64 809941a9a00a8156bdc548d279f2e1d72c727446517e07e5d5b63c0531a216d2"; do
	set -- $pin
	[ -f "$OUT/$1/busybox" ] && continue
	curl -fsSLo "$tmp/$1.apk" "https://dl-cdn.alpinelinux.org/alpine/v3.24/main/$1/busybox-static-$ver.apk"
	echo "$2  $tmp/$1.apk" | sha256sum -c --quiet
	mkdir -p "$OUT/$1" "$tmp/$1"
	tar -xzf "$tmp/$1.apk" -C "$tmp/$1" bin/busybox.static 2>/dev/null
	install -m 755 "$tmp/$1/bin/busybox.static" "$OUT/$1/busybox"
	echo "$OUT/$1/busybox: busybox $ver ($1)"
done
