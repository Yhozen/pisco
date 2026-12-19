#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# build-app.sh <image.exe> <out dir>: lift an app, compile it with the runtime into <out dir>/app.wasm
# Environment: WASI_SDK (default ~/tools/wasi-sdk-34.0-x86_64-linux), JOBS (parallel compiles), OPT (default -O2)
# A 32-bit app (the lifter says so in <out dir>/app.env) gets the runtime built for a 32-bit guest
# (-DGUEST_BITS=32), the stdcall argument sizes of its imports (`pisco gen imports`, needs llvm-mingw's
# import libraries), and its own memory layout: see "the memory layout" below.
# BASE picks the runtime (a base of bases/, which lists its files; `pisco sources` reads them): windows-x86,
# windows-x64, xbox-series, linux-x64, linux-rv64, linux-a64, ps5, microvm-x64, dos, atari-2600 or atari-800xl (an Atari cartridge: only BASE says so); default: linux-x64 for an x86-64 ELF (the lifter says so too: OS=linux), linux-rv64 for a riscv64 one (OS=linuxrv64; RV_MEM_MB, default 128: its memory), linux-a64 for an aarch64 one (OS=linuxa64; A_MEM_MB likewise), ps5 for a
# PS5 executable (OS=ps5), microvm-x64 for a machine's image such as a kernel (OS=microvm), dos for a DOS extender's LE program (OS=dos),
# windows-x86 for a 32-bit title, windows-x64 for another 64-bit one. A title links
# only its base's files and every library of the base (LICENSING.md); with RECIPE, the recipe's base and libraries.
# WIDTH=wasm64: the app built for a 64-bit memory (Memory64) of up to 16 GiB, so its guest memory can pass 4 GiB
# (docs/memory.md); a 64-bit Windows app on base windows-x64 only, with the C library tools/setup-toolchain.sh wasm64
# builds (WASM64_SYSROOT, default ~/tools/wasm64-sysroot-34.1). Default: wasm32, a memory of at most 4 GiB.
# HIGH_HEAP=1 (with WIDTH=wasm64): the runtime's data and heap above 4 GiB, so that everything malloc, HeapAlloc and
# VirtualAlloc give is there and a pointer cut to 32 bits shows (docs/memory.md). The images and the runtime's stack
# stay below.
# LOAD="<file>=<name> ...": DLLs the app loads itself (LoadLibrary), lifted with it and loaded on demand (the lifter's
# --load; a recipe's [code] load does the same for pisco build). <name> is the DLL's path in the app's folder.
# RECIPE=<recipe.toml>: the app's recipe (CPU features, registry values, builtin DLLs), as `pisco recipe --json` reads it
# (pisco is the one reader of recipes); `pisco gen recipe` takes that.
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd); exe=$1; out=$2; mkdir -p "$out"
# (the wasi-sdk of this machine: Linux or macOS, x86-64 or arm64, as tools/setup-toolchain.sh fetches it)
case "$(uname -s)-$(uname -m)" in Darwin-arm64) WASI_HOST=arm64-macos ;; Darwin-*) WASI_HOST=x86_64-macos ;; *-aarch64) WASI_HOST=arm64-linux ;; *) WASI_HOST=x86_64-linux ;; esac
W=${WASI_SDK:-$HOME/tools/wasi-sdk-34.0-$WASI_HOST}/bin
JOBS=${JOBS:-$(nproc 2>/dev/null || sysctl -n hw.ncpu)}
TARGET="--target=wasm32-wasip1-threads -matomics -mbulk-memory -msimd128 -mnontrapping-fptoint -msign-ext"
WIDTH=${WIDTH:-wasm32}; MAX_MEMORY=4294967296
case $WIDTH in
  wasm32) ;;
  wasm64) W64=${WASM64_SYSROOT:-$HOME/tools/wasm64-sysroot-34.1}
    [ -f "$W64/sysroot/lib/wasm64-wasip1-threads/libc.a" ] || { echo "build-app.sh: no C library for wasm64 in $W64 (tools/setup-toolchain.sh wasm64)" >&2; exit 2; }
    TARGET="--target=wasm64-wasip1-threads --sysroot=$W64/sysroot -resource-dir=$W64/resource -matomics -mbulk-memory -msimd128 -mnontrapping-fptoint -msign-ext"
    MAX_MEMORY=17179869184 ;;   # 16 GiB: what the JS API allows a 64-bit memory
  *) echo "build-app.sh: WIDTH is wasm32 or wasm64, not $WIDTH" >&2; exit 2 ;;
esac
[ -z "${HIGH_HEAP:-}" ] || [ "$WIDTH" = wasm64 ] || { echo "build-app.sh: HIGH_HEAP is for WIDTH=wasm64" >&2; exit 2; }
# (objects of the other width are not linked: the lifted code's are compiled again)
[ "$(cat "$out/width" 2>/dev/null || echo wasm32)" = "$WIDTH" ] || rm -f "$out"/app*.c.o "$out"/prog-*/app*.c.o
echo "$WIDTH" > "$out/width"
# DLL_DIR=<folder>: the DLLs the app imports from its system folder (an image's C:\WINDOWS\system32), lifted with it
PISCO=$root/target/release/pisco; [ -x "$PISCO" ] || { echo "build-app.sh: $PISCO is not built (cargo build --release -p pisco)" >&2; exit 2; }
RJ=""; if [ -n "${RECIPE:-}" ]; then RJ=$out/recipe.json; "$PISCO" recipe "$RECIPE" --json > "$RJ" || exit 2; fi
# a cartridge has no header to know it by: the base says what it is
PLATFORM=""; case "${BASE:-}" in atari-2600|atari-800xl) PLATFORM="--platform $BASE" ;; esac
"$root/target/release/lifter" "$exe" "$out/app.c" $PLATFORM $(for l in ${LOAD:-}; do printf -- "--load %s " "$l"; done) --split "${SPLIT:-8}" ${TRACE_PC:+--trace-pc} ${DLL_DIR:+--dll-dir "$DLL_DIR=c:/WINDOWS/system32"} $([ -n "$RJ" ] && "$PISCO" gen lifter-options "$RJ")
GUEST_BITS=64; IMAGE_LOW=0; IMAGE_HIGH=0; FIXED_BASE=0; OS=windows
[ -f "$out/app.env" ] && . "$out/app.env"
[ -z "${PROFILE:-}" ] || { echo "build-app.sh: PROFILE is gone; BASE=windows-x86, windows-x64, xbox-series or linux-x64" >&2; exit 2; }
if [ -n "${RECIPE:-}" ] && [ -z "${BASE:-}" ]; then RT_FILES=$("$PISCO" sources "$(dirname "$RECIPE")")
else
  # (a case, not $(... || { ...; }): the bash of macOS, 3.2, cannot read braces inside $( ))
  if [ -z "${BASE:-}" ]; then case $OS in linux) BASE=linux-x64 ;; ps5) BASE=ps5 ;; microvm) BASE=microvm-x64 ;; dos) BASE=dos ;; atari2600) BASE=atari-2600 ;; linuxrv64) BASE=linux-rv64 ;; linuxa64) BASE=linux-a64 ;; atari800xl) BASE=atari-800xl ;;
    *) if [ "$GUEST_BITS" = 32 ]; then BASE=windows-x86; else BASE=windows-x64; fi ;; esac; fi
  RT_FILES=$("$PISCO" sources "base/$BASE:1" --all-libraries)
fi
RT_FILES=$(for f in $RT_FILES; do echo "$root/$f"; done)
# (a 32-bit app has its 4 GiB already; the other runtimes' hosts and the console's address tags are wasm32's)
if [ "$WIDTH" = wasm64 ] && { [ "$GUEST_BITS" != 64 ] || [ "$OS" != windows ] || ! echo "$RT_FILES" | grep -q '/rt/windows-x64/'; }; then
  echo "build-app.sh: WIDTH=wasm64 is for a 64-bit Windows app on base windows-x64 only" >&2; exit 2; fi
"$PISCO" gen recipe ${RJ:+"$RJ"} > "$out/recipe.gen.c"
# the import table: every IMP(dll, name) the runtime defines, and for a 32-bit app the stdcall sizes
"$PISCO" gen imports "$GUEST_BITS" "$out" "$out/imports.gen.c" $RT_FILES
CF="$TARGET -mllvm -wasm-enable-sjlj ${OPT:--O2} -fno-strict-aliasing -I$root/rt -Wno-everything -DGUEST_BITS=$GUEST_BITS"
# The compiler's memory analysis looks further than its defaults (100 to 150 instructions, then it gives up): a lifted
# function is long, and a register written at its top is read hundreds of instructions on. With the defaults a store
# to the Cpu that a later one replaces stays (Stockfish's four hottest functions: 2,048 stores to the Cpu, 1,646 with
# these), at no cost in compile time measured on them.
CF="$CF -mllvm -memdep-block-scan-limit=2000 -mllvm -memdep-block-number-limit=5000 -mllvm -dse-memoryssa-scanlimit=2000 -mllvm -dse-memoryssa-walklimit=1000 -mllvm -dse-memoryssa-defs-per-block-limit=50000 -mllvm -earlycse-mssa-optimization-cap=5000"
[ "$OS" = linux ] && CF="$CF -DGUEST_LINUX=1"   # the x87 at its full precision (rt/cpu.h fpx), in the lifted code and the runtime alike
# a machine's image (rt/microvm-x64): memory through its MMU (rt/cpu.h), jumps between functions as tail calls
# (and its programs are Linux programs: the x87 at its full precision, as a Linux app's)
[ "$OS" = microvm ] && CF="$CF -DGUEST_MACHINE=1 -DGUEST_LINUX=1 -mtail-call"
# a DOS program (rt/dos): its interrupts, ports and segment registers are the runtime's calls (rt/cpu.h GUEST_DOS);
# its memory starts at 0 (the interrupt table), so an access there is not undefined
[ "$OS" = dos ] && CF="$CF -DGUEST_DOS=1 -fno-delete-null-pointer-checks"
# a riscv64 program (the lifter's RV64 front end, rt/linux-rv64): its memory is one array of RV_MEM_MB (default 128)
# MiB in the module's data, which the initial memory has to hold, with the stack, the runtime's data and a copy of the
# ELF's loadable bytes (at most the file's size)
INITIAL_MEMORY=67108864
ELF_MB=$(( ($(wc -c < "$exe") + 1048575) >> 20 ))
if [ "$OS" = linuxrv64 ]; then RV_MEM_MB=${RV_MEM_MB:-128}; CF="$CF -DRV_MEM_MB=$RV_MEM_MB -fno-slp-vectorize"; INITIAL_MEMORY=$(( (RV_MEM_MB + ELF_MB + 24) << 20 )); fi
# an aarch64 program (the lifter's AArch64 front end, rt/linux-a64): the same, A_MEM_MB (default 128) MiB
if [ "$OS" = linuxa64 ]; then A_MEM_MB=${A_MEM_MB:-128}; CF="$CF -DA_MEM_MB=$A_MEM_MB -fno-slp-vectorize"; INITIAL_MEMORY=$(( (A_MEM_MB + ELF_MB + 24) << 20 )); fi
# The memory layout. By default the runtime's stack, data and heap come first and the images sit above them
# (the lifter moves them there). An image that has to load low (a 32-bit app's exe at 0x400000, often with no
# relocations) gets a gap instead: the runtime's stack below it, the runtime's data and heap above it.
LAYOUT="--stack-first,-z,stack-size=8388608"
# (a Linux program that is not position-independent loads low too: 0x400000 unless its link said otherwise)
if [ "$GUEST_BITS" = 32 ] || { [ "$OS" = linux ] && [ $((IMAGE_LOW)) -lt $((0x10000000)) ]; }; then
  [ $((IMAGE_LOW)) -ge $((0x100000)) ] || { echo "build-app.sh: an image at $IMAGE_LOW leaves no room for the runtime's stack below it" >&2; exit 1; }
  stack=$(( IMAGE_LOW < 0x800000 ? IMAGE_LOW : 0x800000 )); stack=$(( stack & ~0xFFFF ))
  LAYOUT="--stack-first,-z,stack-size=$stack,--global-base=$(( (IMAGE_HIGH + 0xFFFFF) & ~0xFFFFF ))"
  # images that end high (BioShock Remastered's exe is linked at 0x10900000): the memory starts with room for the
  # runtime's data above them. Below 48 MiB the 64 MiB every app starts with holds it
  if [ $(( ((IMAGE_HIGH + 0xFFFFF) & ~0xFFFFF) + (16 << 20) )) -gt $INITIAL_MEMORY ]; then INITIAL_MEMORY=$(( ((IMAGE_HIGH + 0xFFFFF) & ~0xFFFFF) + (64 << 20) )); fi
fi
# a DOS program owns the first megabyte too (the interrupt table, the BIOS's data, DOS memory, the VGA at 0xA0000):
# the runtime's stack goes after its data instead of below the image
if [ "$OS" = dos ]; then LAYOUT="-z,stack-size=8388608,--no-stack-first,--global-base=$(( (IMAGE_HIGH + 0xFFFFF) & ~0xFFFFF ))"; fi
# the high heap: the runtime's data at 4 GiB, its heap after it; the images in the gap below, as a 32-bit app's
if [ -n "${HIGH_HEAP:-}" ]; then LAYOUT="--stack-first,-z,stack-size=8388608,--global-base=4294967296"; INITIAL_MEMORY=4362076160; fi   # (4 GiB + 64 MiB)
# PROGRAMS="<elf>...": a machine's programs (its kernel's initramfs), each lifted on its own under its name (lifter
# --user; they may share addresses), in <out>/prog-<name>/, and listed in programs.gen.c for rt/microvm-x64/run.c
progs=""; list=""; decl=""
for p in ${PROGRAMS:-}; do
  n=$(basename "$p" | tr -c 'a-zA-Z0-9_\n' '_' | sed 's/^\([0-9]\)/_\1/'); mkdir -p "$out/prog-$n"
  "$root/target/release/lifter" "$p" "$out/prog-$n/app.c" --split "${SPLIT:-8}" --user "$n" > "$out/prog-$n/lifter.log" 2>&1 || { echo "build-app.sh: the lifter failed on $p ($out/prog-$n/lifter.log)" >&2; exit 1; }
  progs="$progs $out/prog-$n"; decl="$decl extern const ProgramDef ${n}_program;"; list="$list &${n}_program,"
done
[ -z "$progs" ] || printf '#include "cpu.h"\n%s\nconst ProgramDef *const rt_programs[] = {%s};\nconst unsigned rt_program_count = %d;\n' "$decl" "$list" "$(echo $progs | wc -w)" > "$out/programs.gen.c"
[ -n "$progs" ] || rm -f "$out/programs.gen.c" "$out/programs.gen.o"
# SIDE_PROGRAMS="<elf>...": a machine's programs each in a module of its own (<out>/<name>.wasm, a wasm side module:
# position-independent, it imports this module's memory, table and functions; the host loads it, SW_PROGRAMS). The
# app's module exports what they import
side_exports=""
for p in ${SIDE_PROGRAMS:-}; do
  n=$(basename "$p" | tr -c 'a-zA-Z0-9_\n' '_' | sed 's/^\([0-9]\)/_\1/'); sd="$out/side-$n"; mkdir -p "$sd"
  "$root/target/release/lifter" "$p" "$sd/app.c" --split "${SPLIT:-8}" --user "$n" > "$sd/lifter.log" 2>&1 || { echo "build-app.sh: the lifter failed on $p ($sd/lifter.log)" >&2; exit 1; }
  for f in "$sd"/app*.c; do [ "$f.o" -nt "$f" ] && [ "$f.o" -nt "$root/rt/cpu.h" ] && [ "$f.o" -nt "$root/rt/avx.h" ] && [ "$f.o" -nt "$root/rt/modules.h" ] || echo "$f"; done | xargs -r -P "$JOBS" -I{} sh -c '"$0"/clang $1 -fPIC -ffreestanding -c "{}" -o "{}.o"' "$W" "$CF"
  "$W/wasm-ld" -shared --experimental-pic --shared-memory --export="${n}_program" --unresolved-symbols=import-dynamic -o "$out/$n.wasm" "$sd"/app*.c.o
  side_exports="$side_exports $(node -e 'const m = new WebAssembly.Module(require("fs").readFileSync(process.argv[1])); console.log(WebAssembly.Module.imports(m).filter((i) => (i.module === "env" && i.kind === "function") || i.module === "GOT.mem").map((i) => i.name).join(" "))' "$out/$n.wasm")"
done
# (a machine's app always exports them, with rt/microvm-x64/side-exports.txt: a program may be lifted when it first runs)
[ "$OS" = microvm ] && side_exports="$side_exports $(grep -v '^#' "$root/rt/microvm-x64/side-exports.txt")"
SIDE_LINK=""; [ -z "${side_exports// }" ] || SIDE_LINK="-Wl,--export-table,--growable-table,--export=__stack_pointer$(for x in $(echo $side_exports | tr ' ' '\n' | sort -u); do printf ',--export=%s' "$x"; done)"
# lifted code: freestanding, no libc. Compiled again when the C or a header it reads (rt/cpu.h, rt/avx.h, rt/modules.h) is newer than its object
for f in "$out"/app*.c $(for d in $progs; do ls "$d"/app*.c; done); do [ "$f.o" -nt "$f" ] && [ "$f.o" -nt "$root/rt/cpu.h" ] && [ "$f.o" -nt "$root/rt/avx.h" ] && [ "$f.o" -nt "$root/rt/modules.h" ] || echo "$f"; done | xargs -r -P "$JOBS" -I{} sh -c '"$0"/clang $1 -ffreestanding -c "{}" -o "{}.o"' "$W" "$CF"
# XMA2 / Opus decoding: FFmpeg's decoders when tools/build-ffmpeg-audio.sh has built them (else silent voices)
FF="$root/out/ffmpeg"; AUDIO_LIBS=""
if [ -f "$FF/lib/libavcodec.a" ]; then AUDIO_LIBS="$FF/lib/libavcodec.a $FF/lib/libswresample.a $FF/lib/libavutil.a -lm"; fi
echo "$RT_FILES" | grep -q "/audio_codec\.c$" || AUDIO_LIBS=""
[ "$WIDTH" = wasm32 ] || AUDIO_LIBS=""   # (FFmpeg's decoders are built for wasm32)
rm -f "$out"/rt_*.o   # another base's objects must not be linked
for f in $RT_FILES; do b=$(echo "${f#$root/rt/}" | tr / _ | sed "s/\.c$//"); X=""; [ "$(basename "$f" .c)" = audio_codec ] && [ -n "$AUDIO_LIBS" ] && X="-DSW_AUDIO_CODECS -I$FF/include"
  [ "$(jobs -r | wc -l)" -lt "$JOBS" ] || wait   # (at most JOBS at a time)
  "$W/clang" $CF $X -c "$f" -o "$out/rt_$b.o" & done
"$W/clang" $CF -c "$out/imports.gen.c" -o "$out/imports.gen.o"
"$W/clang" $CF -c "$out/recipe.gen.c" -o "$out/recipe.gen.o"
[ ! -f "$out/programs.gen.c" ] || "$W/clang" $CF -c "$out/programs.gen.c" -o "$out/programs.gen.o"
wait
"$W/clang" $TARGET -pthread "$out"/app*.c.o $(for d in $progs; do ls "$d"/app*.c.o; done) $([ -f "$out/programs.gen.o" ] && echo "$out/programs.gen.o") "$out"/rt_*.o "$out/imports.gen.o" "$out/recipe.gen.o" $AUDIO_LIBS -o "$out/app.wasm" -mllvm -wasm-enable-sjlj -lsetjmp \
  -Wl,--import-memory,--shared-memory,--initial-memory=$INITIAL_MEMORY,--max-memory=$MAX_MEMORY,--export=wasi_thread_start,--export=rt_last_pc,--export=rt_pc_ring,$LAYOUT \
  -Wl,--export=__heap_base $SIDE_LINK
