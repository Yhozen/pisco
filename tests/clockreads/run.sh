#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Run from the repository root (tests/run.sh clockreads). fixtures/clockreads (a mingw x86-64 program that reads the
# clock as an engine does: QueryPerformanceCounter millions of times a second, rdtsc in a wait loop, on one thread and
# on four) built as wasm32, and as wasm64 where this Node compiles a 64-bit module (24 or later), and run in Node.
# A read must take under MAX_NS (default 60) nanoseconds once the program reads that often (each one went to the host's
# JavaScript clock: 87 ns here, a fifth of Gothic 1 Remake's render thread in Chrome; now a load of a word after a fence,
# which is an mfence on x86: 46 ns here, 21 in Chrome on an M1); the reads only go forward, on
# one thread and across threads; a wait of 53 cycles of rdtsc (Unreal's, before a thread sleeps) lasts under WAIT_US
# (default 20) microseconds, alone and with six threads spinning beside it (with a clock that moves by a ticker's 0.1 ms
# it lasted until the next tick, and Gothic's frames took 58 ms in place of 35 on an M1); Sleep(50) is 48 to 90 ms by
# QueryPerformanceCounter; two reads around some 3 ms of work
# differ, but for 5 times of 100 (a busy machine can hold the ticker up that long); and over 1.2 s of reads and sleeps it keeps to the date within 5 ms. Skipped without llvm-mingw (tools/setup-toolchain.sh mingw).
set -euo pipefail
out=out/clockreads
MINGW=${MINGW:-$HOME/tools/llvm-mingw-20261117-ucrt-ubuntu-22.04-x86_64}
if [ ! -x "$MINGW/bin/x86_64-w64-mingw32-clang" ]; then echo "skip  clockreads: no llvm-mingw in MINGW=$MINGW (tools/setup-toolchain.sh mingw)"; exit 0; fi
max=${MAX_NS:-60} wait=${WAIT_US:-20}
cargo build -q --release -p pisco-lifter -p pisco
fixtures/clockreads/build.sh "$out" > /dev/null
widths=(wasm32)
if [ "$(node -p 'process.versions.node.split(".")[0] >= 24')" = true ] && [ -f "${WASM64_SYSROOT:-$HOME/tools/wasm64-sysroot-34.1}/sysroot/lib/wasm64-wasip1-threads/libc.a" ]; then widths+=(wasm64)
else echo "skip  clockreads wasm64: Node $(node -v) does not compile a 64-bit module, or no wasm64 C library (tools/setup-toolchain.sh wasm64)"; fi
fail=0; said=()
for w in "${widths[@]}"; do
    WIDTH=$w JOBS=${JOBS:-2} tools/build-app.sh "$out/clockreads.exe" "$out/$w" > "$out/build-$w.log" 2>&1 || { tail -20 "$out/build-$w.log"; exit 1; }
    SW_STRICT=1 timeout 300 node web/run-node.mjs "$out/$w/app.wasm" "$out/clockreads.exe" > "$out/$w.txt" 2>&1 || { cat "$out/$w.txt"; exit 1; }
    r=$(node --input-type=module - "$out/$w.txt" "$max" "$wait" <<'JS'
import { readFileSync } from 'node:fs';
const [file, max, wait] = process.argv.slice(2), t = readFileSync(file, 'utf8'), bad = [];
const num = (re) => { const m = t.match(re); if (!m) { bad.push(`no line ${re}`); return NaN; } return +m[1]; };
const q = num(/QueryPerformanceCounter: \d+ reads in [\d.]+ ms, ([\d.]+) ns a read/), r = num(/rdtsc: ([\d.]+) ns a read/);
if (!(q < +max)) bad.push(`QueryPerformanceCounter: ${q} ns a read, more than ${max}`);
if (!(r < +max)) bad.push(`rdtsc: ${r} ns a read, more than ${max}`);
if (num(/QueryPerformanceCounter: went back (\d+) times/) !== 0) bad.push('QueryPerformanceCounter went back');
if (num(/rdtsc: [\d.]+ ns a read, went back (\d+) times/) !== 0) bad.push('rdtsc went back');
if (num(/was after it (\d+) times/) !== 0) bad.push('a read on one thread was before one another thread made earlier');
const w1 = num(/a wait of 53 cycles: ([\d.]+) us/), w6 = num(/a wait of 53 cycles, six threads spinning beside it: ([\d.]+) us/);
if (!(w1 < +wait)) bad.push(`a wait of 53 cycles: ${w1} us, more than ${wait}`);
if (!(w6 < +wait)) bad.push(`a wait of 53 cycles beside six spinning threads: ${w6} us, more than ${wait}`);
const none = num(/no time passed (\d+) times of 100/); if (!(none <= 5)) bad.push(`no time passed between two reads with work between them, ${none} times of 100`);
const s = num(/Sleep\(50\): ([\d.]+) ms/); if (!(s >= 48 && s <= 90)) bad.push(`Sleep(50) took ${s} ms`);
const m = t.match(/against the date: ([\d.]+) ms by QueryPerformanceCounter, ([\d.]+) ms by the date/);
if (!m || Math.abs(+m[1] - +m[2]) > 5) bad.push(`against the date: ${m ? `${m[1]} and ${m[2]} ms` : 'no line'}`);
console.log(bad.length ? `FAIL ${bad.join('; ')}` : `ok QueryPerformanceCounter ${q} ns a read, rdtsc ${r} ns, a wait of 53 cycles ${w1} and ${w6} us, Sleep(50) ${s} ms`);
JS
)
    case $r in FAIL*) echo "clockreads $w: ${r#FAIL }"; cat "$out/$w.txt"; fail=1 ;; *) said+=("$w: ${r#ok }") ;; esac
done
[ $fail = 0 ] || exit 1
echo "clockreads: $(IFS=';'; echo "${said[*]}" | sed 's/;/; /g')"
