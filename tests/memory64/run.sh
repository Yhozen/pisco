#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Run from the repository root (tests/run.sh memory64; docs/memory.md). Three checks:
#   1. lifted code alone (no runtime) at 5 GiB: the FNV workload above 5 GiB, in plain and shared memory, against its
#      native checksum. WAMR and Wasmtime are optional (docs/research/wamr-unkernel-tabc.md).
#   2. fixtures/memory64 (a mingw program, memory past 4 GiB) built with WIDTH=wasm64 and run in Node, one process per
#      size (3.9, 4, 4.1, 5 and 8 GiB, then 12): what it prints must be what it prints under Wine
#      (fixtures/memory64/expected.txt, Wine's run of the five; tools/oracle-wine/oracle.sh run makes it again), its
#      highest address past 4 GiB from 4.1 GiB on, and the process's peak resident memory under MEM_PEAK_MIB (default
#      3072: the regions are touched sparsely, a word every MiB). Skipped without llvm-mingw or the wasm64 C library
#      (tools/setup-toolchain.sh mingw wasm64).
#      Then --reserve (VirtualAlloc's reserve, commit and decommit, VirtualQuery's states): 12 GiB as wasm64 and 3 GiB as
#      wasm32, each as Wine prints it (fixtures/memory64/expected-reserve-<GiB>.txt).
#   3. the same app in headless Chrome at 4.1 and 8 GiB (tools/run-chrome.mjs): what Node printed, and the peak resident
#      memory of the whole browser (all its processes) under MEM_PEAK_MIB. Skipped without google-chrome (CHROME=).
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
        -fno-vectorize -fno-slp-vectorize -Irt "${flags[@]}" "$out/lifted.c" tests/memory64/probe.c \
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
W64=${WASM64_SYSROOT:-$HOME/tools/wasm64-sysroot-34}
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
