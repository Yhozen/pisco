#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/run.sh p9: the guest's files are AgentFS files too (docs/linux.md#the-9p-share). Linux mounts a folder of the machine's
# state file over virtio-9p (SW_9P=/files, rt/microvm-x64/p9.c, web/p9.mjs) and writes a small file, a folder and a
# file larger than a 9P message; AgentFS's own command (out/tools/agentfs, tools/setup-agentfs.sh cli) reads them from
# the file, or the SDK when it is not built. A snapshot ends the run with a file open; the host then writes a file of
# its own into the state file, and a second process goes on from the snapshot: the guest reads the host's file, reads
# on through the descriptor it had open, and writes again, which the host reads. Skipped without the AgentFS SDK or the
# Linux image (IMG: another one, built with this runtime).
set -uo pipefail
root=$(cd "$(dirname "$0")/.." && pwd); cd "$root"
d=${OUT:-out/p9}; mkdir -p $d
[ -f out/npm/node_modules/agentfs-sdk/dist/index_node.js ] || { echo "no AgentFS SDK in out/npm (tools/setup-agentfs.sh): nothing checked"; exit 0; }
img=${IMG:-out/images/linux}
[ -f $img/index.json ] || { echo "no Linux image at $img (target/release/pisco build recipes/linux): nothing checked"; exit 0; }
fail() { echo "$*"; exit 1; }
db=$d/p9.db; rm -f $db $db-wal
# the state file's files, as AgentFS reads them: its command when it is built, else the SDK
cli=out/tools/agentfs
afs_cat() { if [ -x $cli ]; then $cli fs $db cat "$1" 2>/dev/null; else node -e "
  const sdk = await import('./out/npm/node_modules/agentfs-sdk/dist/index_node.js'); const a = await sdk.AgentFS.open({ path: process.argv[1] });
  process.stdout.write(await a.fs.readFile(process.argv[2]));" --input-type=module $db "$1"; fi; }
afs_write() { if [ -x $cli ]; then $cli fs $db write "$1" "$2" > /dev/null 2>&1; else node -e "
  const sdk = await import('./out/npm/node_modules/agentfs-sdk/dist/index_node.js'); const a = await sdk.AgentFS.open({ path: process.argv[1] });
  await a.fs.writeFile(process.argv[2], Buffer.from(process.argv[3]));" --input-type=module $db "$1" "$2"; fi; }
cmd="$(cat recipes/linux/cmdline) rdinit=/bin/sh"
input1() ({ printf '%s\n' 'mount -t devtmpfs dev /dev; mount -t proc proc /proc; mkdir -p /mnt' \
    'mount -t 9p -o trans=virtio,version=9p2000.L state /mnt && echo "mounted: $(grep " /mnt " /proc/mounts | cut -d" " -f1,3)"' \
    'echo "hello from the guest" > /mnt/hello; mkdir /mnt/dir; seq 1 100000 > /mnt/dir/big; ln -s hello /mnt/link' \
    'echo "guest: $(ls /mnt | tr "\n" " ")$(wc -c < /mnt/dir/big) bytes, $(sha256sum < /mnt/dir/big | cut -c1-16), link to $(readlink /mnt/link)"' \
    'exec 3< /mnt/dir/big; read -r first <&3; echo "first line: $first"' \
    '(i=0; while true; do i=$((i+1)); echo $i >> /mnt/count; done) & sleep 2; echo READY""SNAP'; sleep 600; })
t0=$(date +%s)
SW_STATE=$db SW_9P=/files SW_SNAPSHOT_ON=READYSNAP SW_CONSOLE=tty SW_CMDLINE="$cmd" timeout 600 node web/run-node.mjs $img < <(input1) > $d/run1.txt 2>&1
out1=$(tr -d '\r' < $d/run1.txt)
grep -q '^mounted: state 9p$' <<< "$out1" || fail "the guest did not mount the share ($d/run1.txt)"
grep -q '^pisco: snapshot .* chunks of [0-9]* KiB' <<< "$out1" || fail "no snapshot ($d/run1.txt)"
guest=$(grep '^guest: ' <<< "$out1" | tail -1)
want=$(seq 1 100000 | sha256sum | cut -c1-16)
[ "$guest" = "guest: dir hello link 588895 bytes, $want, link to hello" ] || fail "the guest saw otherwise in /mnt ($d/run1.txt): ${guest:-nothing}"
# the host reads what the guest wrote, from the state file
[ "$(afs_cat /files/hello)" = "hello from the guest" ] || fail "AgentFS does not read the guest's /mnt/hello in $db: $(afs_cat /files/hello | head -c 80)"
got=$(afs_cat /files/dir/big | sha256sum | cut -c1-16)
[ "$got" = "$want" ] || fail "AgentFS reads the guest's /mnt/dir/big otherwise ($got, the guest wrote $want)"
# the host writes a file into the state file while the machine is in it, suspended
afs_write /files/from-host "written by the host while the machine slept"
at=$(afs_cat /files/count | wc -l)
input2() ({ printf '%s\n' 'echo "host: $(cat /mnt/from-host)"; read -r second <&3; echo "second line: $second"' \
    'sleep 2; kill $!; sleep 1' \
    'echo "after the snapshot" > /mnt/after; sync; echo "listing: $(ls /mnt | tr "\n" " ")"' \
    'printf "\000" | dd of=/dev/port bs=1 seek=244 count=1 2>/dev/null'; sleep 600; })
SW_STATE=$db SW_9P=/files SW_CONSOLE=tty timeout 600 node web/run-node.mjs $img < <(input2) > $d/run2.txt 2>&1
out2=$(tr -d '\r' < $d/run2.txt)
grep -q '^pisco: snapshot .* read from the file in' <<< "$out2" || fail "the second run did not go on from the snapshot ($d/run2.txt)"
grep -qx 'host: written by the host while the machine slept' <<< "$out2" || fail "the guest did not read the host's file ($d/run2.txt)"
grep -qx 'second line: 2' <<< "$out2" || fail "the descriptor the guest had open did not read on after the snapshot ($d/run2.txt)"
grep -qx 'listing: after count dir from-host hello link ' <<< "$out2" || fail "the guest's listing after the snapshot is otherwise ($d/run2.txt)"
[ "$(afs_cat /files/after)" = "after the snapshot" ] || fail "AgentFS does not read what the guest wrote after the snapshot"
# a loop that appended to a file over 9P all along: the snapshot fell between two of its messages, none lost or twice
n=$(afs_cat /files/count | wc -l)
afs_cat /files/count | awk '$0 != NR { bad = 1 } END { exit bad }' || fail "the guest's counter file over 9P is not 1..$n in order: a write lost or repeated across the snapshot"
[ "${at:-0}" -gt 0 ] && [ "$n" -gt "$at" ] || fail "the guest's loop over 9P did not go on after the snapshot (${at:-0} lines, then $n)"
reader=$([ -x $cli ] && echo "agentfs $($cli --version | cut -d' ' -f2)" || echo "agentfs-sdk")
echo "Linux mounted /files of $db over 9P; $reader read its files (588895 bytes, $want), the guest read the host's"
echo "a snapshot with a file open and a loop writing over 9P went on in another process: the open file read on, the loop's $at lines then $n, 1..$n in order ($(( $(date +%s) - t0 )) s)"
