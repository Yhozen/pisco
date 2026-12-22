#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/run.sh snapshot: a machine's state as one file (docs/linux.md#what-it-took-k15-the-machines-state-in-a-file-node). The test kernel (fixtures/microvm-hello)
# is snapshotted in ring 3 and goes on from the file in another process, to its end, as an unbroken run prints it. Then
# Linux: a shell writes a file in its tmpfs, sets a variable and starts a counter in the background; a snapshot ends
# the run; a second process goes on from the AgentFS file, where the file, the variable and the counter (still
# counting) are all there, and the file appended to there reads back with both of its lines. Then autosaves, the
# clock after a snapshot, and a disk read after going on, in the next snapshot. The half whose machine is not there is
# said to be left out. snapshot.sh can: whether there is anything to check, and if not why (tests/run.sh then says skip).
set -uo pipefail
root=$(cd "$(dirname "$0")/.." && pwd); cd "$root"
d=out/snapshot; mkdir -p $d
[ -f out/npm/node_modules/agentfs-sdk/dist/index_node.js ] || { echo "no AgentFS SDK in out/npm (tools/setup-agentfs.sh)"; exit 1; }
fail() { echo "$*"; exit 1; }
h=out/microvm-hello; img=${IMG:-out/images/linux}
why=$(fixtures/microvm-hello/build.sh can) || [ -x $h/hello ] || [ -f $img/index.json ] || { echo "$why; and no Linux image at $img"; exit 1; }
[ "${1:-}" != can ] || exit 0

# ---- the test kernel: snapshotted when it has printed its timer's line, then gone on from the file ----
if [ -x "$h/hello" ] || fixtures/microvm-hello/build.sh $h > $d/hello-build.log 2>&1; then
  tools/build-app.sh $h/hello $h/wasm > $d/hello-lift.log 2>&1 || fail "the test kernel did not build ($d/hello-lift.log)"
  rm -f $d/hello.db*
  SW_STATE=$d/hello.db SW_SNAPSHOT_ON="timer: 3 ticks" timeout 120 node web/run-node.mjs $h/wasm/app.wasm $h/hello > $d/hello1.txt 2>&1
  grep -q '^pisco: snapshot .* chunks of [0-9]* KiB' $d/hello1.txt || fail "the test kernel took no snapshot ($d/hello1.txt)"
  SW_STATE=$d/hello.db timeout 120 node web/run-node.mjs $h/wasm/app.wasm $h/hello > $d/hello2.txt 2> $d/hello2.err
  grep -q '^pisco: snapshot .* read from the file in' $d/hello2.err || fail "the second run did not go on from the snapshot ($d/hello2.err)"
  # what the second run printed after the screen it was given: the rest of the test kernel's lines
  cmp -s <(tr -d '\r' < $d/hello2.txt | grep -v '^pisco: ') fixtures/microvm-hello/expected.txt || { echo "the test kernel, gone on from its snapshot, printed otherwise (< now, > expected):"; diff <(tr -d '\r' < $d/hello2.txt | grep -v '^pisco: ') fixtures/microvm-hello/expected.txt | head -6; exit 1; }
  echo "test kernel: snapshotted at $(sed -n 's/^pisco: snapshot at \(0x[0-9a-f]*\).*/\1/p' $d/hello1.txt), gone on in another process to its end, as fixtures/microvm-hello/expected.txt"
elif [ -n "$why" ]; then echo "test kernel: not checked: $why"
else fail "the test kernel did not build ($d/hello-build.log)"; fi

# ---- Linux: a shell's state across two processes ----
[ -f $img/index.json ] || { echo "no Linux image at $img (target/release/pisco build recipes/linux): Linux not checked"; exit 0; }
cmd="$(cat recipes/linux/cmdline) rdinit=/bin/sh"
rm -f $d/linux.db*
# (the console's input stays open, a process substitution the shell does not wait for: a pipe that ended would end the shell, and with it the machine; SW_CONSOLE=tty: the
# machine on the host's clock, as when someone types)
input1() ({ printf '%s\n' 'mount -t devtmpfs dev /dev; mount -t proc proc /proc; cd /tmp; echo "written before the snapshot" > note; X=42' \
    '(i=0; while true; do i=$((i+1)); echo $i > /tmp/count; sleep 1; done) &' \
    'sleep 3; echo "count at the snapshot: $(cat /tmp/count)"; echo READY""SNAP'; sleep 600; })
SW_STATE=$d/linux.db SW_SNAPSHOT_ON=READYSNAP SW_CONSOLE=tty SW_CMDLINE="$cmd" timeout 600 node web/run-node.mjs $img < <(input1) > $d/linux1.txt 2>&1
grep -q '^pisco: snapshot .* chunks of [0-9]* KiB' $d/linux1.txt || fail "Linux took no snapshot ($d/linux1.txt)"
at=$(tr -d '\r' < $d/linux1.txt | sed -n 's/^count at the snapshot: \([0-9]*\)$/\1/p' | tail -1)
input2() ({ printf '%s\n' 'echo "note: $(cat note), X=$X, count: $(cat count)"; sleep 2; echo "after 2 s: $(cat count), in $(pwd)"' \
    'echo "written after going on" >> note; echo "read back: $(while read l; do printf "%s|" "$l"; done < note)"' \
    'printf "\000" | dd of=/dev/port bs=1 seek=244 count=1 2>/dev/null'; sleep 600; })
SW_STATE=$d/linux.db SW_CONSOLE=tty timeout 600 node web/run-node.mjs $img < <(input2) > $d/linux2.txt 2>&1
out=$(tr -d '\r' < $d/linux2.txt)
grep -q '^pisco: snapshot .* read from the file in' <<< "$out" || fail "the second run did not go on from the snapshot ($d/linux2.txt)"
line=$(grep '^note: ' <<< "$out" | tail -1); after=$(sed -n 's/^after 2 s: \([0-9]*\), in .*/\1/p' <<< "$out" | tail -1)
now=$(sed -n 's/.*count: \([0-9]*\)$/\1/p' <<< "$line")
[[ "$line" == "note: written before the snapshot, X=42, count: "* ]] || fail "the shell's file or variable did not survive ($d/linux2.txt): ${line:-nothing}"
[ -n "$at" ] && [ -n "$now" ] && [ -n "$after" ] && [ "$now" -ge "$at" ] && [ "$after" -gt "$now" ] || fail "the counter did not go on (at the snapshot ${at:-?}, then ${now:-?}, 2 s later ${after:-?}; $d/linux2.txt)"
grep -q '^after 2 s: .*, in /tmp$' <<< "$out" || fail "the shell's working folder did not survive ($d/linux2.txt)"
grep -q '^read back: written before the snapshot|written after going on|$' <<< "$out" || fail "a file written after going on did not read back in the same run ($d/linux2.txt)"
size=$(du -k $d/linux.db | cut -f1)
echo "Linux: a shell's file, variable, folder and background counter ($at, then $now, then $after) went on from $d/linux.db ($size KiB) in another process"

# ---- Linux: autosaves (docs/linux.md#autosaves). The first snapshot above within its
# bound; then a shell autosaved every second, the newest two kept: each autosave after the first copies only what
# changed, the old ones and the chunks only they held go, and a second process goes on from the last one after the
# first was killed ----
first=$(tr -d '\r' < $d/linux1.txt | sed -n 's/^pisco: snapshot .*(\([0-9]*\) new, \([0-9]*\) KiB gzipped).*/\2/p' | head -1)
[ -n "$first" ] && [ "$first" -le "${SNAPSHOT_KIB_MAX:-10240}" ] || fail "the shell's snapshot is ${first:-?} KiB gzipped, more than ${SNAPSHOT_KIB_MAX:-10240} KiB ($d/linux1.txt)"
rm -f $d/auto.db*
input3() ({ printf '%s\n' 'mount -t devtmpfs dev /dev; mount -t proc proc /proc; cd /tmp' \
    '(i=0; while true; do i=$((i+1)); echo $i > /tmp/count; sleep 1; done) &' \
    'echo "the shell idles"'; sleep 600 > /dev/null 2>&1; })
# (the run ends as a closed tab does: killed, between two autosaves)
SW_STATE=$d/auto.db SW_AUTOSAVE=1 SW_AUTOSAVE_KEEP=2 SW_CONSOLE=tty SW_CMDLINE="$cmd" timeout 12 node web/run-node.mjs $img < <(input3) > $d/auto1.txt 2>&1
out=$(tr -d '\r' < $d/auto1.txt)
n=$(grep -c '^pisco: snapshot .* (autosave)' <<< "$out"); waits=$(sed -n 's/^pisco: snapshot at .*, the machine waited \([0-9.]*\) ms$/\1/p' <<< "$out" | tr '\n' ' ')
[ "$n" -ge 4 ] || fail "$n autosaves in 12 s, not one a second ($d/auto1.txt)"
grep -q '^pisco: pruned ' <<< "$out" || fail "no autosave was pruned ($d/auto1.txt)"
# (the last three autosaves, once the shell idles, copied a part of what the first did: what changed, and the runtime's own)
copied=$(sed -n 's/^pisco: snapshot at .* chunks looked at, \([0-9]*\) copied.*/\1/p' <<< "$out")
whole=$(head -1 <<< "$copied"); later=$(tail -3 <<< "$copied" | awk -v w="$whole" '$1 * 3 > w' | wc -l)
# (an image built before the runtime marked pages copies all of it each time: rebuild it, pisco build recipes/linux)
if grep -q ' of RAM), the machine waited' <<< "$out"; then [ "$later" = 0 ] || fail "an autosave of the idle shell copied more than a third of what the first did ($d/auto1.txt)"
else echo "the image's runtime does not say which pages were written (built before S3): what the autosaves copied not checked"; fi
node --input-type=module - $d/auto.db > $d/auto-check.txt <<'JS' || fail "the autosaves' file is not as it should be: $(cat $d/auto-check.txt)"
const sdk = await import('./out/npm/node_modules/agentfs-sdk/dist/index_node.js'), st = await import('./web/state.mjs');
const afs = await sdk.AgentFS.open({ path: process.argv[2] }), list = await st.listSnapshots(afs), held = new Set();
for (const m of list) for (const [, h] of (await st.readJSON(afs, `/machine/snapshots/${m.id}.json`)).chunks) held.add(h);
const dir = (await afs.fs.stat('/machine/chunks')).ino, stored = (await afs.getDatabase().prepare('SELECT name FROM fs_dentry WHERE parent_ino = ?').all(dir)).length;
console.log(`${list.length} snapshots, ${stored} chunks stored, ${held.size} held`);
if (list.length !== 2 || !list.every((m) => m.auto) || stored !== held.size) process.exit(1);
JS
input4() ({ printf '%s\n' 'sleep 2; echo "count gone on: $(cat /tmp/count)"' 'printf "\000" | dd of=/dev/port bs=1 seek=244 count=1 2>/dev/null'; sleep 600 > /dev/null 2>&1; })
SW_STATE=$d/auto.db SW_CONSOLE=tty timeout 600 node web/run-node.mjs $img < <(input4) > $d/auto2.txt 2>&1
gone=$(tr -d '\r' < $d/auto2.txt | sed -n 's/^count gone on: \([0-9]*\)$/\1/p' | tail -1)
[ -n "$gone" ] && [ "$gone" -ge 3 ] || fail "the shell did not go on from its last autosave ($d/auto2.txt)"
echo "Linux: the snapshot $first KiB gzipped; $n autosaves in 12 s (the machine waited $waits ms), the newest 2 kept ($(cat $d/auto-check.txt)); the last went on in another process (count $gone)"

# ---- Linux: the clock after a snapshot goes on (docs/linux.md#the-clock-after-a-snapshot). A machine fed from a pipe
# that ends keeps its virtual clock, which jumps from timer to timer when idle, so its snapshots are taken in timer
# code as often as not; one of them (in a timer interrupt or softirq when there is one) goes on in a process where
# someone types: there the clock is the host's, and the guest's uptime moves as fast as the host's time ----
rm -f $d/clock.db*
printf '%s\n' 'mount -t devtmpfs dev /dev; mount -t proc proc /proc' '(while true; do sleep 1; done) &' 'echo "the shell idles"' |
  SW_STATE=$d/clock.db SW_AUTOSAVE=1 SW_AUTOSAVE_KEEP=30 SW_CMDLINE="$cmd" timeout 15 node web/run-node.mjs $img > $d/clock1.txt 2>&1
pcs=$(node tools/state.mjs $d/clock.db --json | node -e 'for (const s of JSON.parse(require("fs").readFileSync(0)).snapshots) console.log(s.id, s.pc.slice(2).padStart(16, "0"))')
[ -n "$pcs" ] || fail "the machine on its virtual clock took no autosave ($d/clock1.txt)"
# (each snapshot's place, by the kernel's symbols when they are there: the last function that starts at or below it)
syms=out/linux/vmlinux; [ -f $syms ] && pcs=$(nm -n $syms | awk '$2 ~ /^[tTwW]$/ { print $1, $3 }' | awk -v pcs="$pcs" '
  BEGIN { n = split(pcs, p, "\n") } { s[NR] = $1; f[NR] = $2 }
  END { for (i = 1; i <= n; i++) { split(p[i], a, " "); w = "?"; for (k = 1; k <= NR && s[k] <= a[2]; k++) w = f[k]; print a[1], a[2], w } }')
pick=$(grep -E ' (hrtimer_|__hrtimer|run_timer|__run_timer|call_timer_fn|tick_|timer_|__sysvec_apic_timer|sysvec_apic_timer|local_apic_timer|handle_softirqs|__do_softirq)' <<< "$pcs" | tail -1)
[ -n "$pick" ] || pick=$(tail -1 <<< "$pcs")
read -r id pc fn <<< "$pick"
input5() ({ sleep 2; printf '%s\n' 'echo U1 $(cat /proc/uptime)'; sleep 10; printf '%s\n' 'echo U2 $(cat /proc/uptime)'; sleep 1
  printf '%s\n' 'printf "\000" | dd of=/dev/port bs=1 seek=244 count=1 2>/dev/null'; sleep 600 > /dev/null 2>&1; })
SW_STATE=$d/clock.db SW_SNAPSHOT_AT=$id SW_CONSOLE=tty timeout 120 node web/run-node.mjs $img < <(input5) 2>&1 |
  while IFS= read -r l; do printf '%s %s\n' "$EPOCHREALTIME" "${l//$'\r'/}"; done > $d/clock2.txt
grep -q '^[0-9.]* pisco: snapshot .* read from the file in' $d/clock2.txt || fail "the run did not go on from the autosave $id ($d/clock2.txt)"
rate=$(grep -a '^[0-9.]* U[12] ' $d/clock2.txt | awk '{ t[NR] = $1; u[NR] = $3 } END { if (NR == 2 && t[2] > t[1]) printf "%.3f", (u[2] - u[1]) / (t[2] - t[1]) }')
[ -n "$rate" ] || fail "the guest's uptime was not read twice ($d/clock2.txt)"
awk -v r="$rate" 'BEGIN { exit !(r > 0.95 && r < 1.05) }' || fail "gone on from a snapshot at 0x$pc ($fn), the guest's clock ran $rate times as fast as the host's ($d/clock2.txt)"
echo "Linux: a machine on its virtual clock, snapshotted at 0x$pc ($fn), went on where someone types: its clock ran $rate times as fast as the host's"

# ---- Linux: what a device writes into RAM after going on is in the next snapshot. The guest writes 4 MiB of lines to
# its disk and drops its caches; a snapshot. A second process goes on and reads the disk (virtio-blk writes it into the
# page cache, rt/microvm-x64/mmu.c phys_write: marked written); a snapshot. A third goes on from that one and reads the
# disk again from its page cache: every line must be there ----
rm -f $d/disk.db*
input6() ({ printf '%s\n' 'mount -t devtmpfs dev /dev; mount -t proc proc /proc; cd /tmp; printf "p%062d\n" 0 > f' \
    'for i in 1 2 3 4 5 6 7 8 9 10 11 12 13 14 15 16; do cat f f > g; mv g f; done; dd if=f of=/dev/vda bs=1M 2>/dev/null; rm f' \
    'echo 3 > /proc/sys/vm/drop_caches; echo READY""ONE'; sleep 600 > /dev/null 2>&1; })
SW_STATE=$d/disk.db SW_DISK=8M SW_SNAPSHOT_ON=READYONE SW_CONSOLE=tty SW_CMDLINE="$cmd" timeout 300 node web/run-node.mjs $img < <(input6) > $d/disk1.txt 2>&1
grep -q '^pisco: snapshot .* chunks of [0-9]* KiB' $d/disk1.txt || fail "Linux with a disk took no snapshot ($d/disk1.txt)"
input7() ({ printf '%s\n' 'echo "read: $(cat /dev/vda | grep -c "^p")"; echo READY""TWO'; sleep 600 > /dev/null 2>&1; })
SW_STATE=$d/disk.db SW_DISK=8M SW_SNAPSHOT_ON=READYTWO SW_CONSOLE=tty timeout 300 node web/run-node.mjs $img < <(input7) > $d/disk2.txt 2>&1
input8() ({ printf '%s\n' 'echo "cached: $(cat /dev/vda | grep -c "^p")"; printf "\000" | dd of=/dev/port bs=1 seek=244 count=1 2>/dev/null'; sleep 600 > /dev/null 2>&1; })
SW_STATE=$d/disk.db SW_DISK=8M SW_CONSOLE=tty timeout 300 node web/run-node.mjs $img < <(input8) > $d/disk3.txt 2>&1
read1=$(tr -d '\r' < $d/disk2.txt | sed -n 's/^read: \([0-9]*\)$/\1/p' | tail -1); read2=$(tr -d '\r' < $d/disk3.txt | sed -n 's/^cached: \([0-9]*\)$/\1/p' | tail -1)
[ "$read1" = 65536 ] && [ "$read2" = 65536 ] || fail "the disk's 65536 lines read ${read1:-?} after going on, ${read2:-?} from the next snapshot ($d/disk2.txt, $d/disk3.txt)"
echo "Linux: a disk read after going on was in the next snapshot: 65536 lines of 65536 from the page cache in a third process"
