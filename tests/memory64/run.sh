#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Run from the repository root (tests/run.sh memory64; docs/memory.md). Three checks:
#   1. lifted code alone (no runtime) at 5 GiB: the FNV workload above 5 GiB, in plain and shared memory, against its
#      native checksum. WAMR and Wasmtime are optional (docs/folded.md#wamr-unkernel-tabc).
#   2. fixtures/memory64 (a mingw program, memory past 4 GiB) built with WIDTH=wasm64 and run in Node, one process per
#      size (3.9, 4, 4.1, 5 and 8 GiB, then 12): what it prints must be what it prints under Wine
#      (fixtures/memory64/expected.txt, Wine's run of the five; tools/oracle-wine/oracle.sh run makes it again), its
#      highest address past 4 GiB from 4.1 GiB on, and the process's peak resident memory under MEM_PEAK_MIB (default
#      3072: the regions are touched sparsely, a word every MiB). Skipped without llvm-mingw or the wasm64 C library
#      (tools/setup-toolchain.sh mingw wasm64).
#      Then --reserve (VirtualAlloc's reserve, commit and decommit, VirtualQuery's states): 12 GiB as wasm64 and 3 GiB as
#      wasm32, each as Wine prints it (fixtures/memory64/expected-reserve-<GiB>.txt).
#      Then the high heap (HIGH_HEAP=1): --where must print what Wine prints (fixtures/memory64/expected-where.txt) with
#      every address it gives (the heap's, malloc's, VirtualAlloc's, the stacks') past 4 GiB, and its thread's five
#      sleeps of 20 ms taking their time (a sleep's pointers past 4 GiB: docs/memory.md); --lowmem (ezFoundation's
#      start: the low 4 GiB reserved, fixtures/memory64/expected-lowmem.txt) with both heaps, under 512 MiB resident; hello, threads, cxx and
#      dll (tests/regress.sh) must pass every check so built. Then the fixture as an image: tests/memory64/recipe
#      ([hints.pisco] width = "wasm64") built by `pisco build`, its config saying a 64-bit memory, run by `pisco run`
#      (--where and 4.1 GiB, as Wine and Node printed them), and again with PISCO_HIGH_HEAP=1 (its addresses past 4 GiB).
#   3. the same app in headless Chrome at 4.1 and 8 GiB (tools/run-chrome.mjs): what Node printed, and the peak resident
#      memory of the whole browser (all its processes) under MEM_PEAK_MIB; then the high-heap image's --where. Skipped
#      without google-chrome (CHROME=).
set -euo pipefail
out=out/memory64
clang=${WASI_SDK:-$HOME/tools/wasi-sdk-34.0-x86_64-linux}/bin/clang
want=48e7c13380222325   # fixtures/bench-native, FNV over 64 MiB
limit=$(( (5 << 30) + (64 << 20) ))
mkdir -p "$out"
cargo build -q --release -p pisco-lifter -p pisco
rustc --edition=2021 --target=x86_64-unknown-linux-gnu --crate-type=lib --emit=obj \
    -C opt-level=3 -C panic=abort tests/memory64/fnv.rs -o "$out/fnv.o"
ld -m elf_x86_64 --gc-sections -e hash "$out/fnv.o" -o "$out/fnv"
target/release/lifter "$out/fnv" "$out/lifted.c"

if ! command -v wamrc >/dev/null || ! command -v iwasm >/dev/null; then
    echo "skip  WAMR: put wamrc and a Memory64-enabled iwasm on PATH"
fi
command -v wasmtime >/dev/null || echo "skip  Wasmtime: wasmtime is not on PATH"
for kind in plain shared; do
    wasm="$out/$kind.wasm"
    flags=()
    if [[ $kind == shared ]]; then flags=(-DSHARED -matomics -mbulk-memory -Wl,--shared-memory); fi
    "$clang" --target=wasm64-unknown-unknown -O2 -ffreestanding -fno-strict-aliasing -nostdlib \
        -fno-vectorize -fno-slp-vectorize -Irt ${flags[@]+"${flags[@]}"} "$out/lifted.c" tests/memory64/probe.c \
        -Wl,--no-entry,--export=check,--initial-memory=131072,--max-memory="$limit" -o "$wasm"
    node --input-type=module - "$wasm" "$want" "$limit" <<'JS'
import { readFileSync } from 'node:fs';
import assert from 'node:assert/strict';
const [file, expected, limit] = process.argv.slice(2);
const { instance } = await WebAssembly.instantiate(readFileSync(file));
assert.equal(instance.exports.check().toString(16), expected);
assert.equal(instance.exports.memory.buffer.byteLength, Number(limit));
JS
    if command -v wamrc >/dev/null && command -v iwasm >/dev/null; then
        wamrc --bounds-checks=1 --enable-multi-thread -o "$out/$kind.aot" "$wasm"
        for module in "$wasm" "$out/$kind.aot"; do
            iwasm --heap-size=0 -f check "$module" | tee "$module.log"
            grep -Fxq "0x$want:i64" "$module.log"
        done
    fi
    if command -v wasmtime >/dev/null; then
        wasmtime run -W threads=y,shared-memory=y -O memory-reservation="$limit" \
            --invoke check "$wasm" | tee "$wasm.wasmtime.log"
        grep -Fxq "$((16#$want))" "$wasm.wasmtime.log"
    fi
done
echo "memory64: lifted FNV at 5 GiB matches the native checksum in plain and shared memory"

# ---- the fixture, as a wasm64 app in Node ----
MINGW=${MINGW:-$HOME/tools/llvm-mingw-20261117-ucrt-ubuntu-22.04-x86_64}
W64=${WASM64_SYSROOT:-$HOME/tools/wasm64-sysroot-34.1}
if [ ! -x "$MINGW/bin/x86_64-w64-mingw32-clang" ]; then echo "skip  fixture: no llvm-mingw in MINGW=$MINGW (tools/setup-toolchain.sh mingw)"; exit 0; fi
if [ ! -f "$W64/sysroot/lib/wasm64-wasip1-threads/libc.a" ]; then echo "skip  fixture: no wasm64 C library in $W64 (tools/setup-toolchain.sh wasm64)"; exit 0; fi
fixtures/memory64/build.sh "$out" > /dev/null
WIDTH=wasm64 JOBS=${JOBS:-2} tools/build-app.sh "$out/memory64.exe" "$out/wasm64" > "$out/build64.log" 2>&1 || { tail -20 "$out/build64.log"; exit 1; }
peak_max=${MEM_PEAK_MIB:-3072}; strip() { grep -v -e '^addr:' -e '^memory64: stride' -e ' failed$'; }
: > "$out/node.txt"
for s in 3.9 4 4.1 5 8 12; do
    SW_STRICT=1 timeout 300 tests/memory64/peak.sh node web/run-node.mjs "$out/wasm64/app.wasm" "$out/memory64.exe" "$s" > "$out/node-$s.txt" 2> "$out/node-$s.err" || { cat "$out/node-$s.txt" "$out/node-$s.err"; exit 1; }
    addr=$(grep '^addr:' "$out/node-$s.txt"); peak=$(sed -n 's/^peak: \([0-9]*\) MiB.*/\1/p' "$out/node-$s.err")
    high=$(echo "$addr" | sed -n 's/.*highest \(0x[0-9a-f]*\).*/\1/p')
    if [ "$s" != 3.9 ] && [ "$s" != 4 ] && [ $((high)) -le $((0xffffffff)) ]; then echo "memory64: $s GiB: the highest address $high is not past 4 GiB"; exit 1; fi
    [ "$peak" -le "$peak_max" ] || { echo "memory64: $s GiB: $peak MiB resident, more than $peak_max"; exit 1; }
    grep -q '^  ok$' "$out/node-$s.txt" || { cat "$out/node-$s.txt"; exit 1; }
    [ "$s" = 12 ] || strip < "$out/node-$s.txt" >> "$out/node.txt"
    echo "memory64: $s GiB in Node, wasm64: ${addr#addr: }; $(sed 's/^peak: //' "$out/node-$s.err" | tail -1)"
done
if ! diff <(strip < fixtures/memory64/expected.txt) "$out/node.txt" > "$out/node.diff"; then echo "memory64: differs from Wine's (< Wine, > ours):"; head -20 "$out/node.diff"; exit 1; fi
echo "memory64: fixtures/memory64 at 3.9, 4, 4.1, 5 and 8 GiB prints what it prints under Wine; 12 GiB checks itself (Wine refuses 12 GiB on this 8 GB machine)"

# ---- a reservation committed in pieces (--reserve): 12 GiB as wasm64, 3 GiB as wasm32, each as Wine's ----
JOBS=${JOBS:-2} tools/build-app.sh "$out/memory64.exe" "$out/wasm32" > "$out/build32.log" 2>&1 || { tail -20 "$out/build32.log"; exit 1; }
for case in wasm64:12 wasm32:3; do
    w=${case%:*} g=${case#*:}
    SW_STRICT=1 timeout 300 tests/memory64/peak.sh node web/run-node.mjs "$out/$w/app.wasm" "$out/memory64.exe" --reserve="$g" > "$out/reserve-$w.txt" 2> "$out/reserve-$w.err" || { cat "$out/reserve-$w.txt" "$out/reserve-$w.err"; exit 1; }
    peak=$(sed -n 's/^peak: \([0-9]*\) MiB.*/\1/p' "$out/reserve-$w.err")
    [ "$peak" -le "$peak_max" ] || { echo "memory64: a $g GiB reservation: $peak MiB resident, more than $peak_max"; exit 1; }
    if ! diff fixtures/memory64/expected-reserve-$g.txt <(grep -v '^addr:' "$out/reserve-$w.txt") > "$out/reserve-$w.diff"; then echo "memory64: --reserve=$g as $w differs from Wine's (< Wine, > ours):"; head -20 "$out/reserve-$w.diff"; exit 1; fi
    echo "memory64: a $g GiB reservation committed in pieces, $w: as Wine's, $(sed -n 's/^peak: //p' "$out/reserve-$w.err")"
done

# ---- the high heap: everything the app is given past 4 GiB ----
high() {   # every address of the "addr: <what> 0x..., ..." lines in $1 past 4 GiB
    local bad; bad=$(grep '^addr: HeapAlloc' "$1" | grep -o '0x[0-9a-f]*' | while read -r a; do [ $((a)) -gt $((0xffffffff)) ] || echo "$a"; done)
    [ -z "$bad" ] || { echo "memory64: $2: below 4 GiB: $bad ($(grep '^addr: HeapAlloc' "$1"))"; return 1; }
}
WIDTH=wasm64 HIGH_HEAP=1 JOBS=${JOBS:-2} tools/build-app.sh "$out/memory64.exe" "$out/wasm64-high" > "$out/build64-high.log" 2>&1 || { tail -20 "$out/build64-high.log"; exit 1; }
SW_STRICT=1 timeout 300 node web/run-node.mjs "$out/wasm64-high/app.wasm" "$out/memory64.exe" --where > "$out/where-high.txt" 2>&1 || { cat "$out/where-high.txt"; exit 1; }
if ! diff fixtures/memory64/expected-where.txt <(grep -v '^addr:' "$out/where-high.txt") > "$out/where-high.diff"; then echo "memory64: --where with the high heap differs from Wine's (< Wine, > ours):"; cat "$out/where-high.diff"; exit 1; fi
high "$out/where-high.txt" "the high heap" || exit 1
echo "memory64: the high heap in Node: --where as Wine's, $(grep '^addr: HeapAlloc' "$out/where-high.txt" | sed 's/^addr: //')"
# ezFoundation's start (--lowmem): the low 4 GiB reserved, then VirtualAlloc and HeapAlloc past it; sparse
for w in wasm64 wasm64-high; do
    SW_STRICT=1 timeout 300 tests/memory64/peak.sh node web/run-node.mjs "$out/$w/app.wasm" "$out/memory64.exe" --lowmem > "$out/lowmem-$w.txt" 2> "$out/lowmem-$w.err" || { cat "$out/lowmem-$w.txt" "$out/lowmem-$w.err"; exit 1; }
    if ! diff fixtures/memory64/expected-lowmem.txt <(grep -v '^addr:' "$out/lowmem-$w.txt") > "$out/lowmem-$w.diff"; then echo "memory64: --lowmem as $w differs from Wine's (< Wine, > ours):"; cat "$out/lowmem-$w.diff"; exit 1; fi
    peak=$(sed -n 's/^peak: \([0-9]*\) MiB.*/\1/p' "$out/lowmem-$w.err"); [ "$peak" -le 512 ] || { echo "memory64: --lowmem as $w: $peak MiB resident, more than 512"; exit 1; }
    echo "memory64: --lowmem as $w: as Wine's, $(grep '^addr:' "$out/lowmem-$w.txt" | sed 's/^addr: lowmem: //'); $(sed -n 's/^peak: //p' "$out/lowmem-$w.err")"
done
code=0; WIDTH=wasm64 HIGH_HEAP=1 JOBS=${JOBS:-2} tests/regress.sh hello threads cxx dll > "$out/regress-high.txt" || code=$?
sed 's/^/memory64: the high heap: /' "$out/regress-high.txt"; [ $code = 0 ] || exit 1

# ---- the fixture as an image with a 64-bit memory ([hints.pisco] width = "wasm64"): pisco build, pisco run ----
P=target/release/pisco
for kind in low high; do
    img=$out/image-$kind; hh=""; [ $kind = high ] && hh=1
    PISCO_HIGH_HEAP=$hh JOBS=${JOBS:-2} $P build tests/memory64/recipe --out "$img" --cache "$out/pisco-cache" > "$out/image-$kind.log" 2>&1 || { tail -20 "$out/image-$kind.log"; exit 1; }
    node tools/check-config.mjs "$img" > /dev/null || exit 1
    node --input-type=module -e 'import { openImageDir } from "./web/image.mjs"; const i = await openImageDir(process.argv[1]); if (i.config.guest?.memory64 !== true) { console.error("memory64: its config does not say a 64-bit memory"); process.exit(1); }' "$img" || exit 1
    SW_STRICT=1 timeout 300 $P run "$img" > "$out/image-$kind.txt" 2>&1 || { cat "$out/image-$kind.txt"; exit 1; }
    if ! diff <(head -1 fixtures/memory64/expected-where.txt; strip < "$out/node-4.1.txt") <(strip < "$out/image-$kind.txt") > "$out/image-$kind.diff"; then
        echo "memory64: the image ($kind heap) differs (< Wine's --where and Node's 4.1 GiB, > the image's):"; head -20 "$out/image-$kind.diff"; exit 1; fi
    [ $kind = low ] || high "$out/image-$kind.txt" "the high-heap image" || exit 1
    echo "memory64: tests/memory64/recipe as a wasm64 image, $kind heap: pisco run prints --where and 4.1 GiB as Wine and Node do; $(grep '^addr: HeapAlloc' "$out/image-$kind.txt" | cut -d, -f1 | sed 's/^addr: //')"
done

# ---- the same app in headless Chrome (tools/run-chrome.mjs): 4.1 and 8 GiB must print what Node printed ----
CHROME=${CHROME:-$(command -v google-chrome || true)}
if [ -z "$CHROME" ]; then echo "skip  Chrome: no google-chrome (CHROME=<binary>)"; exit 0; fi
for s in 4.1 8; do
    SW_STRICT=1 timeout 300 tests/memory64/peak.sh node tools/run-chrome.mjs "$out/wasm64/app.wasm" "$out/memory64.exe" "$s" > "$out/chrome-$s.txt" 2> "$out/chrome-$s.err" || { cat "$out/chrome-$s.txt" "$out/chrome-$s.err"; exit 1; }
    peak=$(sed -n 's/^peak: \([0-9]*\) MiB.*/\1/p' "$out/chrome-$s.err")
    [ "$peak" -le "$peak_max" ] || { echo "memory64: $s GiB in Chrome: $peak MiB resident (the whole browser), more than $peak_max"; exit 1; }
    if ! diff <(grep -v '^gpu:' "$out/chrome-$s.txt" | strip) <(strip < "$out/node-$s.txt") > "$out/chrome-$s.diff"; then echo "memory64: $s GiB: Chrome differs from Node (< Chrome, > Node):"; head -20 "$out/chrome-$s.diff"; exit 1; fi
    echo "memory64: $s GiB in Chrome, wasm64: $(grep '^addr:' "$out/chrome-$s.txt" | sed 's/^addr: //'); $(sed -n 's/^peak: //p' "$out/chrome-$s.err") (Chrome and all its processes)"
done
echo "memory64: Chrome prints what Node prints at 4.1 and 8 GiB"
SW_STRICT=1 timeout 300 tests/memory64/peak.sh node tools/run-chrome.mjs "$out/image-high" --where > "$out/chrome-image.txt" 2> "$out/chrome-image.err" || { cat "$out/chrome-image.txt" "$out/chrome-image.err"; exit 1; }
if ! diff fixtures/memory64/expected-where.txt <(grep -v -e '^gpu:' -e '^image:' -e '^addr:' "$out/chrome-image.txt") > "$out/chrome-image.diff"; then echo "memory64: the high-heap image in Chrome differs from Wine's --where (< Wine, > Chrome):"; cat "$out/chrome-image.diff"; exit 1; fi
high "$out/chrome-image.txt" "the high-heap image in Chrome" || exit 1
echo "memory64: the high-heap image in Chrome: --where as Wine's, $(grep '^addr: HeapAlloc' "$out/chrome-image.txt" | cut -d, -f1 | sed 's/^addr: //'); $(sed -n 's/^peak: //p' "$out/chrome-image.err") (Chrome and all its processes)"
