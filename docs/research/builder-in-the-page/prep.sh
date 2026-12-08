#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# prep.sh <bundle dir> <exe> <lift dir> <rt dir> <gen dir> [lifter options...]: what the page of this experiment reads
# (page.html), as a server would publish it beside the person's own file:
#   lifter.wasm               the lifter built for wasm32-wasip1 (built here if missing)
#   app/<exe>                 the person's program (here: from `pisco build`'s cache, the installer already extracted)
#   inc/                      the headers the lifted C includes: rt/cpu.h, avx.h, modules.h and wasi-libc's few
#   lib/                      wasi-sdk's crt1-command.o, libc.a, libpthread.a, libsetjmp.a, libclang_rt.builtins.a
#                             (wasm32-wasip1-threads): what the link adds
#   rt/                       the base's runtime and the generated tables, compiled ahead (`pisco build`'s cache
#                             rt/*.o and gen/*.o: <rt dir>, <gen dir>)
#   native/                   the same app's lifted C compiled natively (<lift dir>/app*.c.o), to link and compare
#   extract/                  with INSTALLER=<the person's installer> and INNOEXTRACT=<innoextract.wasm from
#                             build-extractors.sh>: both, and the page extracts the program instead of reading app/
#   manifest.json             the lifter's arguments, the compile and link flags, the lists of files
# Environment: WASI_SDK, OPT (-O1), GUEST_BITS (32), STACK and GLOBAL_BASE (the link's layout, as build.rs makes it),
# LIFTER_WASM, INSTALLER, INNOEXTRACT
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd); root=$(cd "$here/../../.." && pwd)
out=$1 exe=$2 lift=$3 rtd=$4 gend=$5; shift 5
S=${WASI_SDK:-$HOME/tools/wasi-sdk-34.0-x86_64-linux}; SYS=$S/share/wasi-sysroot
LW=${LIFTER_WASM:-$HOME/wasm-target/wasm32-wasip1/release/lifter.wasm}
if [ ! -f "$LW" ]; then
  (cd "$root" && CARGO_TARGET_DIR=$HOME/wasm-target RUSTFLAGS="-C link-arg=-zstack-size=268435456" cargo build -q --release -p pisco-lifter --target wasm32-wasip1)
fi
rm -rf "$out"; mkdir -p "$out"/{app,inc/rt,lib,rt,native}
cp "$LW" "$out/lifter.wasm"; cp "$exe" "$out/app/"
for h in cpu.h avx.h modules.h; do cp "$root/rt/$h" "$out/inc/rt/"; done
# wasi-libc's headers the lifted C reaches (clang -M on one piece), kept below inc/sys as a sysroot
for h in $("$S/bin/clang" --target=wasm32-wasip1-threads -ffreestanding -msimd128 -mllvm -wasm-enable-sjlj -I"$root/rt" -DGUEST_BITS="${GUEST_BITS:-32}" -M "$(ls "$lift"/app*.c | head -1)" | tr ' \\' '\n\n' | grep "wasi-sysroot/include/"); do
  r=${h#*wasi-sysroot/}; mkdir -p "$out/inc/sys/$(dirname "$r")"; cp "$h" "$out/inc/sys/$r"
done
L=$SYS/lib/wasm32-wasip1-threads
cp "$L/crt1-command.o" "$L/libc.a" "$L/libpthread.a" "$L/libsetjmp.a" "$out/lib/"
cp "$S"/lib/clang/*/lib/wasm32-unknown-wasip1-threads/libclang_rt.builtins.a "$out/lib/"
cp "$rtd"/*.o "$out/rt/"; cp "$gend"/*.o "$out/rt/"
for o in "$lift"/app*.c.o; do cp "$o" "$out/native/"; done
if [ -n "${INSTALLER:-}" ]; then mkdir -p "$out/extract"; cp "$INSTALLER" "${INNOEXTRACT:?INNOEXTRACT=<innoextract.wasm>}" "$out/extract/"; fi
STACK=${STACK:-4194304} GB=${GLOBAL_BASE:-6291456}
node -e '
const fs = require("fs"), [out, opt, bits, stack, gb, exe, ...lopts] = process.argv.slice(1);
const ls = (d) => fs.readdirSync(out + "/" + d).sort();
const walk = (d) => fs.readdirSync(out + "/" + d, { withFileTypes: true }).flatMap((e) => e.isDirectory() ? walk(d + "/" + e.name) : [d + "/" + e.name]);
fs.writeFileSync(out + "/manifest.json", JSON.stringify({
  exe, lifter: [exe, "app.c", ...lopts], installer: process.env.INSTALLER ? require("path").basename(process.env.INSTALLER) : undefined,
  cflags: ["--target=wasm32-wasip1-threads", "-matomics", "-mbulk-memory", "-msimd128", "-mnontrapping-fptoint", "-msign-ext", "-mllvm", "-wasm-enable-sjlj", opt, "-fno-strict-aliasing", "-Wno-everything", "-Iinc/rt", "--sysroot=inc/sys", "-DGUEST_BITS=" + bits, "-ffreestanding"],
  // wasm-ld as wasi-sdk clang runs it for `pisco build`s link (clang -###), the objects between crt1 and the libraries
  link: { before: ["-m", "wasm32", "-Llib", "lib/crt1-command.o", "-lsetjmp", "--import-memory", "--shared-memory", "--initial-memory=67108864", "--max-memory=4294967296", "--export=wasi_thread_start", "--export=rt_last_pc", "--stack-first", "-z", "stack-size=" + stack, "--global-base=" + gb, "--export=__heap_base", "--shared-memory"],
          after: ["-lpthread", "-lc", "lib/libclang_rt.builtins.a"] },
  inc: walk("inc"), lib: ls("lib"), rt: ls("rt"), native: ls("native"),
}, null, 1));
' "$out" "${OPT:--O1}" "${GUEST_BITS:-32}" "$STACK" "$GB" "$(basename "$exe")" "$@"
du -sh "$out"/* | sed "s|$out/||"
