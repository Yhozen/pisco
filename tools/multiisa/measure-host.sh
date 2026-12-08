#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 Gabriel Perez <gabriel@garox.org>
# The reference rows of the demo page's benchmark table, measured on this
# host one after another (CoreMark auto iterations: each run >= 10 s):
# native x86-64, the pisco-lifted x86-64 build (AOT, wasm) under Node and in
# headless Chrome, and
# qemu-user (Debian's, TCG) for aarch64 and riscv64. Writes JSON to $OUT.
#   GUEST=dir AOT=app.wasm PISCO=checkout OUT=results.json measure-host.sh
set -eu
: "${GUEST:?}" "${AOT:?}" "${PISCO:?}" "${OUT:?}"
ips() { sed -n 's/^Iterations\/Sec *: //p'; }
row() { # label how command...
	label=$1 how=$2; shift 2
	out=$("$@" 2>&1)
	echo "$out" | grep -q 'crclist *: 0xe714' || { echo "CRC check failed: $label" >&2; echo "$out" >&2; exit 1; }
	v=$(echo "$out" | ips); it=$(echo "$out" | sed -n 's/^Iterations *: //p'); s=$(echo "$out" | sed -n 's/^Total time (secs): //p')
	echo "$label: $v it/s ($it it, $s s)" >&2
	printf '{"label":"%s","ips":%s,"how":"%s; %s iterations in %s s, CRCs ok"}' "$label" "$v" "$how" "$it" "$s"
}
when=$(date '+%Y-%m-%d %H:%M %Z')
cpu=$(sed -n 's/^model name\s*: //p' /proc/cpuinfo | head -1)
n=$(row "x86_64 native" "the same static binary run directly on the host ($cpu)" "$GUEST/x86_64/coremark")
a=$(row "x86_64 pisco AOT (wasm, Node $(node --version))" "lifted by pisco to C, clang -O2 to wasm, run by web/run-node.mjs" node "$PISCO/web/run-node.mjs" "$AOT" "$GUEST/x86_64/coremark")
c=$(row "x86_64 pisco AOT (wasm, headless Chrome $(google-chrome --version | sed 's/[^0-9.]//g'))" "the same app.wasm on pisco's own page, tools/run-chrome.mjs" env TIMEOUT=180 node "$PISCO/tools/run-chrome.mjs" "$AOT" "$GUEST/x86_64/coremark")
q1=$(row "aarch64 qemu-user $(qemu-aarch64 --version | sed -n '1s/.*version \([^ ]*\).*/\1/p') (native, TCG)" "Debian qemu-user, host-native JIT, not in a browser" qemu-aarch64 "$GUEST/aarch64/coremark")
q2=$(row "riscv64 qemu-user (native, TCG)" "Debian qemu-user, host-native JIT, not in a browser" qemu-riscv64 "$GUEST/riscv64/coremark")
nv=$(echo "$n" | sed 's/.*"ips":\([0-9.]*\).*/\1/')
cat > "$OUT" <<JSON
{"measured":"$when","native_x86_64":$nv,
 "note":"CoreMark 1f483d5 (zig cc -O2, static musl), auto iterations (each run at least 10 s), CRCs validated; not reportable CoreMark scores. Measured on this box one run each, $when.",
 "rows":[$n,$a,$c,$q1,$q2]}
JSON
cat "$OUT"
