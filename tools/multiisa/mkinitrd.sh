#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 Gabriel Perez <gabriel@garox.org>
# The demo's initramfs: unkernel's base.cpio with a second newc archive
# appended (the kernel unpacks both): the guest programs of every ISA,
# file(1), busybox for x86_64 and riscv64, and the bench script.
# With DOOM=dir (guest/doom/build.sh's output): doomgeneric for each ISA, and
# doom3, which runs all three at once in slots of /dev/fb0 (the WAD is
# mounted by the host at /wad: the page fetches Freedoom and vm.mount()s it).
# RV64_CM / RV64_DOOM: the riscv64 CoreMark and doom lifted ahead of time by pisco (its RV64 front end; WASI modules).
# A64_CM / A64_DOOM: the aarch64 CoreMark and doom lifted ahead of time by pisco (its AArch64 front end; WASI modules).
# DOOM_FILES=dir: Doom's programs (9.4 MiB) go there instead, and the initramfs gets links to them in
# /wad, where the page mounts them with the WAD when Doom starts (a smaller initramfs and snapshot).
#   GUEST=dir UNKERNEL=checkout OUT=file.cpio [AOT=app.wasm] [RV64_CM=m.wasm] [A64_CM=m.wasm] [DOOM=dir [DOOM_AOT=app.wasm]
#   [RV64_DOOM=m.wasm] [A64_DOOM=m.wasm] [DOOM_FILES=dir]] tools/multiisa/mkinitrd.sh
set -eu
here=$(cd "$(dirname "$0")" && pwd)
GUEST=${GUEST:?} UNKERNEL=${UNKERNEL:?} OUT=${OUT:?}
root=$(mktemp -d)
trap 'rm -rf "$root"' EXIT
mkdir -p "$root/usr/bin" "$root/usr/share/misc"
# (i386 when the guest folder has it: kwemu's x86 front end in 32-bit mode, unkernel x86_32.c)
isas="x86_64 aarch64 riscv64"; [ -f "$GUEST/i386/isa" ] && isas="x86_64 i386 aarch64 riscv64"
for a in $isas; do
	mkdir -p "$root/opt/multiisa/$a"
	cp "$GUEST/$a/isa" "$GUEST/$a/coremark" "$root/opt/multiisa/$a/"
	ln -s "/opt/multiisa/$a/isa" "$root/usr/bin/isa-$a"
	ln -s "/opt/multiisa/$a/coremark" "$root/usr/bin/coremark-$a"
	ln -s "/opt/multiisa/$a/coremark" "$root/usr/bin/coremark-$a-jit"
done
# Transparent AOT: the guest kernel's kwaot binfmt (unkernel arch/wasm/kernel/kwaot.c) runs
# an ELF whose translation is in /var/cache/kwaot<real path>@<size>.wasm through
# /usr/lib/kw/kwaot (guest/kwaot/kwaot.c), so coremark-aarch64 or doom-riscv64 runs its
# translation when there is one and on kwemu otherwise. Names ending in -jit always use kwemu.
# (/usr/lib/kw is a link to /kw/layer/usr/lib/kw in unkernel's base.cpio)
mkdir -p "$root/kw/layer/usr/lib/kw" "$root/var/cache/kwaot"
${ZIG:-zig} cc -target aarch64-linux-musl -Os -static -s -o "$root/kw/layer/usr/lib/kw/kwaot" "$here/guest/kwaot/kwaot.c"
# aotcache ELF-PATH SIZE MODULE-PATH
aotcache() {
	mkdir -p "$root/var/cache/kwaot$(dirname "$1")"
	ln -s "$3" "$root/var/cache/kwaot$1@$2.wasm"
}
csize() { wc -c < "$GUEST/$1/coremark" | tr -d ' '; }
# The x86-64 CoreMark lifted ahead of time by pisco (a wasm module): run by
# the guest's binfmt_misc through kwwasi on the host's wasm engine (unkernel's
# WASI programs, with the pisco host imports), beside the emulated binaries.
if [ -n "${AOT:-}" ] && [ -f "$AOT" ]; then
	install -m 755 "$AOT" "$root/opt/multiisa/x86_64/coremark.aot.wasm"
	printf '#!/bin/sh\n# pisco-lifted x86-64 CoreMark; SW_EXE: the ELF its segments are read from\nSW_EXE=/opt/multiisa/x86_64/coremark exec /opt/multiisa/x86_64/coremark.aot.wasm "$@"\n' > "$root/usr/bin/coremark-x86_64-aot"
	chmod 755 "$root/usr/bin/coremark-x86_64-aot"
	aotcache /opt/multiisa/x86_64/coremark "$(csize x86_64)" /opt/multiisa/x86_64/coremark.aot.wasm
fi
if [ -n "${RV64_CM:-}" ] && [ -f "$RV64_CM" ]; then
	install -m 755 "$RV64_CM" "$root/opt/multiisa/riscv64/coremark.aot.wasm"
	ln -s /opt/multiisa/riscv64/coremark.aot.wasm "$root/usr/bin/coremark-riscv64-aot"
	aotcache /opt/multiisa/riscv64/coremark "$(csize riscv64)" /opt/multiisa/riscv64/coremark.aot.wasm
fi
if [ -n "${A64_CM:-}" ] && [ -f "$A64_CM" ]; then
	install -m 755 "$A64_CM" "$root/opt/multiisa/aarch64/coremark.aot.wasm"
	ln -s /opt/multiisa/aarch64/coremark.aot.wasm "$root/usr/bin/coremark-aarch64-aot"
	aotcache /opt/multiisa/aarch64/coremark "$(csize aarch64)" /opt/multiisa/aarch64/coremark.aot.wasm
fi
# Alpine's busybox-static for x86_64 and riscv64 (guest/fetch-busybox.sh), when
# fetched: bb-<isa> runs the same applets in every ISA (the shell's own busybox
# is the aarch64 one).
# (Wrappers, not links: busybox picks the applet from argv[0].)
printf '#!/bin/sh\nexec /bin/busybox "$@"\n' > "$root/usr/bin/bb-aarch64"
chmod 755 "$root/usr/bin/bb-aarch64"
for a in x86_64 riscv64; do
	if [ -f "$GUEST/$a/busybox" ]; then
		cp "$GUEST/$a/busybox" "$root/opt/multiisa/$a/busybox"
		printf '#!/bin/sh\nexec /opt/multiisa/%s/busybox "$@"\n' "$a" > "$root/usr/bin/bb-$a"
		chmod 755 "$root/usr/bin/bb-$a"
	fi
done
cp "$GUEST/file/file" "$root/usr/bin/file"
cp "$GUEST/file/magic.mgc" "$root/usr/share/misc/magic.mgc"
install -m 755 "$here/guest/bench" "$root/usr/bin/bench"
# doomfile SRC GUEST-PATH NAME: in the initramfs, or with DOOM_FILES as DOOM_FILES/NAME and a link to /wad/NAME
doomfile() {
	if [ -n "${DOOM_FILES:-}" ]; then
		mkdir -p "$DOOM_FILES"; install -m 755 "$1" "$DOOM_FILES/$3"; ln -s "/wad/$3" "$root$2"
	else
		install -m 755 "$1" "$root$2"
	fi
}
if [ -n "${DOOM:-}" ]; then
	for a in x86_64 aarch64 riscv64; do
		doomfile "$DOOM/$a/doom" "/opt/multiisa/$a/doom" "doom-$a"
		ln -s "/opt/multiisa/$a/doom" "$root/usr/bin/doom-$a"
		ln -s "/opt/multiisa/$a/doom" "$root/usr/bin/doom-$a-jit"
	done
	# doomcache ISA MODULE-PATH: the translation's cache entry, keyed by where the ELF really is
	doomcache() {
		if [ -n "${DOOM_FILES:-}" ]; then e=/wad/doom-$1; else e=/opt/multiisa/$1/doom; fi
		aotcache "$e" "$(wc -c < "$DOOM/$1/doom" | tr -d ' ')" "$2"
	}
	install -m 755 "$here/guest/doom/doom3" "$root/usr/bin/doom3"
	# DOOM_AOT: the x86-64 doom lifted ahead of time by pisco (from $DOOM/x86_64/doom, the same file).
	if [ -n "${DOOM_AOT:-}" ] && [ -f "$DOOM_AOT" ]; then
		doomfile "$DOOM_AOT" /opt/multiisa/x86_64/doom.aot.wasm doom.aot.wasm
		printf '#!/bin/sh\nSW_EXE=/opt/multiisa/x86_64/doom exec /opt/multiisa/x86_64/doom.aot.wasm "$@"\n' > "$root/usr/bin/doom-x86_64-aot"
		chmod 755 "$root/usr/bin/doom-x86_64-aot"
		doomcache x86_64 /opt/multiisa/x86_64/doom.aot.wasm
	fi
	if [ -n "${RV64_DOOM:-}" ] && [ -f "$RV64_DOOM" ]; then
		doomfile "$RV64_DOOM" /opt/multiisa/riscv64/doom.aot.wasm doom-rv64.aot.wasm
		ln -s /opt/multiisa/riscv64/doom.aot.wasm "$root/usr/bin/doom-riscv64-aot"
		doomcache riscv64 /opt/multiisa/riscv64/doom.aot.wasm
	fi
	if [ -n "${A64_DOOM:-}" ] && [ -f "$A64_DOOM" ]; then
		doomfile "$A64_DOOM" /opt/multiisa/aarch64/doom.aot.wasm doom-a64.aot.wasm
		ln -s /opt/multiisa/aarch64/doom.aot.wasm "$root/usr/bin/doom-aarch64-aot"
		doomcache aarch64 /opt/multiisa/aarch64/doom.aot.wasm
	fi
	mkdir -p "$root/usr/share/doc/doomgeneric"
	cp "$DOOM/FREEDOOM-COPYING.txt" "$root/usr/share/doc/doomgeneric/" 2>/dev/null || true
fi
python3 "$UNKERNEL/guest/tools/mkcpio.py" "$root" "$OUT.extra"
cat "$UNKERNEL/vendor/build/initramfs/base.cpio" "$OUT.extra" > "$OUT"
rm -f "$OUT.extra"
echo "$OUT: $(wc -c < "$OUT") bytes"
