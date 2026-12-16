#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/a64live/run.sh: tools/aotjit/live.sh tiers fixtures/a64bench up from a2w.py's JIT to pisco's lifted code while
# it runs, in one wasm process: the JIT's own profile finds hot chunks, the lifted module loads into the running
# process, and the runs after the tier-up give the same checksums with the tiered functions entered at most a tenth as
# often from the JIT (live.mjs fails otherwise). Three runs of the workloads that cross (fib, objc, virt), then
# fixtures/a64mega's call site with 64 targets: the JIT's profile must have kept most of them; its frame-sized sends
# with 4 targets, lifted in the background while 200 frames go on (live.mjs fails when the tier-up has not come by the
# last), quickly first and then optimized (live.mjs's QUICK); its frame-sized virtual calls with 64 targets, whose
# targets the profile had no room for must be lifted in a second module (live.mjs's re-tier) once the lifted code keeps
# calling the JIT for them; with CACHE, a second start of the frame-sized sends must load the lifted module before its
# first frame, with no tier-up; tools/aotjit/bigprog.py's program of 1,500 functions, where the lift of its few hot
# chunks must leave the rest out (each chunk left in takes a slot of the table, and live.mjs keeps only a few for
# each lift), and whose analysis by the lifter, which costs what the whole program does, must run at the start, once
# (lifter's LIFTER_A64_SERVE); a function of that program that makes 2,000 calls, whose lift clang must compile for
# wasm in a minute at most; and fixtures/a64interp's bytecode interpreter, whose switch is a br through a jump table
# in the JIT and the lift; and a framework two programs share (tools/aotjit/shared.sh), whose hot code the first lifts
# for both
set -euo pipefail
# `run.sh can`: whether this clang and wasm-ld can build tools/aotjit/live-lift.sh's modules ([[clang::noinline]] on a
# statement; wasm-ld's --table-base); if not, why, for tests/run.sh's skip line
if [ "${1:-}" = can ]; then
  d=$(mktemp -d); trap 'rm -rf "$d"' EXIT
  printf 'unsigned long long f(void);\nunsigned long long g(void) { unsigned long long r; [[clang::noinline]] r = f(); return r; }\n' > "$d/p.c"
  clang --target=wasm32 -O2 -nostdlib -Werror -c "$d/p.c" -o "$d/p.o" 2> /dev/null || { echo "this clang has no [[clang::noinline]] on a statement"; exit 1; }
  clang --target=wasm32 -nostdlib -Wl,--no-entry -Wl,--import-undefined -Wl,--export=g -Wl,--table-base=64 -o "$d/p.wasm" "$d/p.o" 2> /dev/null ||
    { echo "this wasm-ld has no --table-base"; exit 1; }
  exit 0
fi
R=$(cd "$(dirname "$0")/../.." && pwd); o=$(mktemp -d); trap 'rm -rf "$o"' EXIT
# the temporary files of live.sh (without OUT) and live.mjs (a lift's C, objects and module each time) go under
# $o/tmp, and must be gone at their end
mkdir "$o/tmp"; export TMPDIR="$o/tmp"
KS="0 5 6" OUT="$o/b" "$R/tools/aotjit/live.sh" 3 1 > "$o/out" || { cat "$o/out"; echo "a64live: the tier-up failed"; exit 1; }
[ "$(grep -c '^  tier-up:' "$o/out")" = 3 ] || { cat "$o/out"; echo "a64live: a workload did not tier up"; exit 1; }
FIXTURE=a64mega KS=3 OUT="$o/m" "$R/tools/aotjit/live.sh" 3 1 > "$o/mega" || { cat "$o/mega"; echo "a64live: a64mega's tier-up failed"; exit 1; }
t=$(sed -n 's/^  tier-up: .* chunks, \([0-9]*\) call targets.*/\1/p' "$o/mega")
[ "${t:-0}" -ge 40 ] || { cat "$o/mega"; echo "a64live: the JIT kept ${t:-no} call targets for a64mega's 64"; exit 1; }
FRAMES=1 KS=4 OUT="$o/f" "$R/tools/aotjit/live.sh" 200 10 > "$o/frames" || { cat "$o/frames"; echo "a64live: the tier-up in the background failed"; exit 1; }
grep -q 'after the tier-up' "$o/frames" || { cat "$o/frames"; exit 1; }
grep -q '^  re-tier: ' "$o/frames" || { cat "$o/frames"; echo "a64live: the quick first lift of the frames was not followed by an optimized one"; exit 1; }
FRAMES=1 KS=7 OUT="$o/v" "$R/tools/aotjit/live.sh" 200 10 > "$o/virt" || { cat "$o/virt"; echo "a64live: the virtual calls' tier-up failed"; exit 1; }
grep -q '^  re-tier: ' "$o/virt" && grep -q 'median after the re-tier' "$o/virt" ||
  { cat "$o/virt"; echo "a64live: the targets a64mega's virtual calls went to the JIT for were not lifted"; exit 1; }
for i in 1 2; do CACHE="$o/cache" FRAMES=1 KS=5 OUT="$o/c" "$R/tools/aotjit/live.sh" 40 10 > "$o/cache$i" ||
  { cat "$o/cache$i"; echo "a64live: a run with CACHE failed"; exit 1; }; done
grep -q '^  cached: ' "$o/cache2" && ! grep -q 'tier-up:' "$o/cache2" ||
  { cat "$o/cache2"; echo "a64live: the second start did not load the module the first one lifted"; exit 1; }
FIXTURE=big BIG=1500 MIN=100 OUT="$o/w" "$R/tools/aotjit/live.sh" 12 10 > "$o/wide" ||
  { cat "$o/wide"; echo "a64live: the tier-up in a framework-sized program failed"; exit 1; }
grep -q '^  tier-up: ' "$o/wide" || { cat "$o/wide"; echo "a64live: bigprog.py's program did not tier up"; exit 1; }
grep -q '^  lifter: analysed the program' "$o/wide" ||
  { cat "$o/wide"; echo "a64live: the lifter did not analyse the program at the start, before the tier-up"; exit 1; }
# a function that makes 2,000 calls (bigprog.py's wide frame), lifted as live-lift.sh does (LIFTER_A64_JIT=1: a call that
# comes back elsewhere returns from the chunk, where the default lift jumps to its switch from each of 2,000 calls): its
# chunk compiled for wasm in a minute at most
mkdir "$o/bf" && python3 "$R/tools/aotjit/bigprog.py" 2000 wide > "$o/bf/big.c"
A="-target aarch64-linux-gnu -O2 -ffreestanding -fno-builtin -fno-stack-protector -fno-pic -mno-outline-atomics -march=armv8-a"
clang $A -c "$o/bf/big.c" -o "$o/bf/big.o" && clang $A -c "$R/fixtures/a64bench/msgsend.S" -o "$o/bf/msgsend.o" &&
  ld.lld -static -e _start -o "$o/bf/big.a64" "$o/bf/big.o" "$o/bf/msgsend.o" && LIFTER_A64_JIT=1 "${LIFTER:-$R/target/release/lifter}" "$o/bf/big.a64" "$o/bf/l.c" > /dev/null 2>&1
w=$(llvm-nm "$o/bf/big.a64" | sed -n 's/^0*\([0-9a-f]*\) T wide$/\1/p'); f=$(grep -l "^u64 c_$w(" "$o"/bf/l_*.c)
s=$(date +%s%N); timeout 60 clang --target=wasm32 -O2 -ffreestanding -nostdlib -I"$R/tools/perf/a64/winc" -w -msimd128 -mbulk-memory \
  -I"$R/rt" -I"$o/bf" -c "$f" -o "$o/bf/wide.o" || { echo "a64live: clang took more than a minute on the lift of a function with 2,000 calls"; exit 1; }
bfms=$(( ($(date +%s%N) - s) / 1000000 )); bf=$(awk -v m="$bfms" 'BEGIN { printf "%.1f", m / 1000 }')
# (the limits on a lift's time below are in that compile's time on this machine, which is about 3 s on 4 cores of an
# x86-64 VM, and grow where there are fewer than 4 cores, as a lift compiles its files on all of them: a machine
# half as fast has twice the time)
lim() { awk -v m="$bfms" -v k="$1" -v n="$(nproc 2> /dev/null || echo 4)" 'BEGIN { printf "%d", m * k * (n < 4 ? 4 / n : 1) }'; }
# two programs that map the same framework at the same addresses: the second loads the module of the framework's hot
# code that the first one lifted before its first run, and gives the checksums it gives without it
OUT="$o/s" "$R/tools/aotjit/shared.sh" > "$o/shared" || { cat "$o/shared"; echo "a64live: the shared framework's module failed"; exit 1; }
grep -q '^  shared: .* lifted by another program' "$o/shared" ||
  { cat "$o/shared"; echo "a64live: the second program did not load the framework's module the first one lifted"; exit 1; }
# the same with a64mega's message sends as the framework, where each frame's time is: the second program's hot code is
# all in the first one's module, and its frames are lifted from the second, with no tier-up of its own
FW=mega OUT="$o/sm" "$R/tools/aotjit/shared.sh" 20 10 > "$o/sharedm" || { cat "$o/sharedm"; echo "a64live: the shared sends' module failed"; exit 1; }
grep -q "^  tier-up: nothing hot beyond the framework's module" "$o/sharedm" ||
  { cat "$o/sharedm"; echo "a64live: the second program lifted again what the first one's module had"; exit 1; }
# a frame of monomorphic sends to 512 classes, all through objc_msgSend's one br: the frame itself, entered once, is
# not hot by the JIT's counts, and each of its sends would cross from the JIT into the lifted objc_msgSend and back;
# the code that keeps calling into the lifted code through the JIT must be lifted too (live.mjs's re-tier), and the
# frames must then be faster than in the JIT
FIXTURE=sites ASYNC=1 QUIET=1 OUT="$o/st" "$R/tools/aotjit/live.sh" 200 10 > "$o/sites" ||
  { cat "$o/sites"; echo "a64live: the frame of sends to 512 classes failed"; exit 1; }
sj=$(sed -n 's/^  median: \([0-9.]*\) ms in the JIT.*/\1/p' "$o/sites"); sr=$(sed -n 's/^  median after the re-tier: \([0-9.]*\) ms.*/\1/p' "$o/sites")
[ -n "$sr" ] && awk -v j="$sj" -v r="$sr" 'BEGIN { exit !(r < j) }' ||
  { cat "$o/sites"; echo "a64live: the frames of sends to 512 classes were not faster lifted (${sr:-none} ms) than in the JIT ($sj ms)"; exit 1; }
# nor slower after the first tier-up than in the JIT: the frame, entered once a run, counts each call it makes as work
# (a2w.py's CALLS), so that it is lifted with the code it calls, not left in the JIT to cross into it 512 times a run;
# and that first lift, with the frame of 512 calls in it, lifts and compiles in under 3 s (4.6 to 5.2 with clang's
# MachineLICM: live-lift.sh's LIVE_CG)
sa=$(sed -n 's/^  median: .* ms in the JIT .*, \([0-9.]*\) ms after the tier-up.*/\1/p' "$o/sites")
[ -n "$sa" ] && awk -v j="$sj" -v a="$sa" 'BEGIN { exit !(a < 1.25 * j) }' ||
  { cat "$o/sites"; echo "a64live: the frames of sends to 512 classes were slower after the first tier-up (${sa:-none} ms) than in the JIT ($sj ms)"; exit 1; }
s1=$(sed -n 's/^  tier-up: .* lift and compile \([0-9]*\) ms.*/\1/p' "$o/sites")
[ -n "$s1" ] && [ "$s1" -lt "$(lim 1)" ] ||
  { cat "$o/sites"; echo "a64live: the first lift of the frame of sends to 512 classes took ${s1:-?} ms to lift and compile (the limit here: $(lim 1) ms)"; exit 1; }
# and that re-tier, 515 chunks, a frame of 512 calls in a loop among them, must lift and compile in under 5 s (it took
# 22 to 28 with LTO, 7 to 8 without)
sc=$(sed -n 's/^  re-tier: .* lift and compile \([0-9]*\) ms.*/\1/p' "$o/sites")
[ -n "$sc" ] && [ "$sc" -lt "$(lim 1.7)" ] ||
  { cat "$o/sites"; echo "a64live: the re-tier of the frame of sends to 512 classes took ${sc:-?} ms to lift and compile (the limit here: $(lim 1.7) ms)"; exit 1; }
# with inline caches (live.mjs's IC=1): the first tier keeps, at objc_msgSend's br, the method each call site's send
# went to, by its return address, and the re-tier copies the lookup into each site and calls that method directly
# when it finds it: the frames after that re-tier must run in under 0.8 of the re-tier's without them, above
IC=1 FIXTURE=sites ASYNC=1 QUIET=1 OUT="$o/sti" "$R/tools/aotjit/live.sh" 200 10 > "$o/sitesi" ||
  { cat "$o/sitesi"; echo "a64live: the frame of sends to 512 classes with inline caches failed"; exit 1; }
si=$(sed -n 's/^  median after the re-tier: \([0-9.]*\) ms.*/\1/p' "$o/sitesi")
[ -n "$si" ] && awk -v i="$si" -v r="$sr" 'BEGIN { exit !(i < 0.8 * r) }' ||
  { cat "$o/sitesi"; echo "a64live: the frames of sends to 512 classes with inline caches (${si:-none} ms) were not under 0.8 of those without ($sr ms)"; exit 1; }
# 2,048 classes: objc_msgSend's br then has 2,049 targets, more than compares pay for (live.mjs's LIFTER_A64_MAXT:
# the lifted code finds the method in its cache of chunks), so the frames after the re-tier must run in under 0.8 of
# the JIT's time (0.84 to 0.9 with the compares); and the first lift, a frame of 2,048 calls, in under 12 s (19 to 22
# with clang's SLP vectorizer, which live-lift.sh's LIVE_CG turns off)
FIXTURE=sites CLASSES=2048 ASYNC=1 QUIET=1 OUT="$o/st2" "$R/tools/aotjit/live.sh" 600 10 > "$o/sites2" ||
  { cat "$o/sites2"; echo "a64live: the frame of sends to 2,048 classes failed"; exit 1; }
tj=$(sed -n 's/^  median: \([0-9.]*\) ms in the JIT.*/\1/p' "$o/sites2"); tq=$(sed -n 's/^  median after the re-tier: \([0-9.]*\) ms.*/\1/p' "$o/sites2")
[ -n "$tq" ] && awk -v j="$tj" -v r="$tq" 'BEGIN { exit !(r < 0.8 * j) }' ||
  { cat "$o/sites2"; echo "a64live: the frames of sends to 2,048 classes after the re-tier (${tq:-none} ms) were not under 0.8 of the JIT's ($tj ms)"; exit 1; }
t1=$(sed -n 's/^  tier-up: .* lift and compile \([0-9]*\) ms.*/\1/p' "$o/sites2")
[ -n "$t1" ] && [ "$t1" -lt "$(lim 4)" ] ||
  { cat "$o/sites2"; echo "a64live: the first lift of the frame of sends to 2,048 classes took ${t1:-?} ms to lift and compile (the limit here: $(lim 4) ms)"; exit 1; }
FIXTURE=a64interp KS=1 OUT="$o/i" "$R/tools/aotjit/live.sh" 3 1 > "$o/interp" || { cat "$o/interp"; echo "a64live: a64interp's tier-up failed"; exit 1; }
grep -q '^  tier-up: 1 chunks' "$o/interp" || { cat "$o/interp"; echo "a64live: a64interp's interpreter did not tier up"; exit 1; }
# and live.sh without OUT leaves nothing either
KS=0 "$R/tools/aotjit/live.sh" 2 1 > "$o/noout" || { cat "$o/noout"; echo "a64live: live.sh without OUT failed"; exit 1; }
left=$(find "$o/tmp" -mindepth 1 -maxdepth 1 | wc -l)
[ "$left" = 0 ] || { ls "$o/tmp"; echo "a64live: live.sh and live.mjs left $left temporary files or directories"; exit 1; }
echo "fib, objc and virt tier up from a2w.py's JIT to pisco's lifted code while they run, in one wasm process: same checksums; a64mega's site with 64 targets: $t kept; its frames tier up in the background: $(sed -n 's/^  median: //p' "$o/frames"); the virtual calls' targets the JIT kept no room for are lifted after: $(sed -n 's/^  median after the re-tier: \([0-9.]* ms\).*/\1/p' "$o/virt") a frame; a second start loads the first one's module: $(sed -n 's/^  first run: \([0-9.]* ms\).*/\1/p' "$o/cache2") the first frame; a function with 2,000 calls compiles in ${bf} s; a64interp's interpreter tiers up; a second program loads a shared framework's module from the first: $(sed -n 's/^shared: //p' "$o/shared"); with message sends: $(sed -n 's/^shared: //p' "$o/sharedm"); sends to 512 classes: $sj ms a frame in the JIT, $sa after the first tier-up (lifted and compiled in $s1 ms), $sr after the re-tier (lifted and compiled in $sc ms); to 2,048 classes: $tj ms in the JIT, $tq after the re-tier (the first lift $t1 ms); to 512 classes with inline caches: $si ms after the re-tier, $sr without"
