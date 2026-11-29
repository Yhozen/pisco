#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/run.sh continue: one state file, the page and Node in turn (docs/linux.md#continue-anywhere). In headless Chrome
# the page boots Linux, a shell writes a file in its tmpfs and sets a variable, and the page takes a snapshot into its
# file in OPFS and pushes it to the server (tools/serve.mjs --states). Chrome is started again with the same profile:
# the page goes on from OPFS. Node goes on from the server's file (SW_STATE), finds the shell as the page left it,
# writes a second file and takes a snapshot; the page pulls that (&pull=1) and finds both files. Skipped without the
# Linux image, Chrome or the AgentFS SDK. Screenshots of each page in out/continue/*.png.
set -uo pipefail
root=$(cd "$(dirname "$0")/.." && pwd); cd "$root"
img=${IMG:-out/images/linux}
[ -f out/npm/node_modules/agentfs-sdk/dist/index_node.js ] || { echo "no AgentFS SDK in out/npm (tools/setup-agentfs.sh): nothing checked"; exit 0; }
[ -f $img/index.json ] || { echo "no Linux image at $img (target/release/pisco build recipes/linux): nothing checked"; exit 0; }
command -v google-chrome > /dev/null || { echo "no google-chrome: nothing checked"; exit 0; }
d=out/continue; rm -rf $d; mkdir -p $d/states
fail() { echo "$*"; exit 1; }
cmd="$(cat recipes/linux/cmdline) rdinit=/bin/sh"
export STATES=$d/states CHROME_PROFILE=$d/profile PORT=${PORT:-$((8100 + RANDOM % 800))} SW_CMDLINE="$cmd" TIMEOUT=${TIMEOUT:-400}
db=$d/states/pisco-continue.db
page() { local name=$1; shift; env "$@" SCREENSHOT=$d/$name.png node tools/run-chrome.mjs $img > $d/$name.txt 2>&1; }
secs() { echo $(( $(date +%s%N) / 1000000 - $1 )); }
now() { echo $(( $(date +%s%N) / 1000000 )); }

# 1. the page: a shell's file and variable, a snapshot into OPFS, pushed to the server
t=$(now)
page page-boot PAGE='state=continue&autosave=0&fresh=1&snapshot_on=PAGE_SNAP&push=1' TYPE_ON='init process|job control' TYPE_AT=2 \
  TYPE=$'mount -t devtmpfs dev /dev; mount -t proc proc /proc; cd /tmp; echo "written in the page" > note; X=page\necho PAGE""_SNAP\n' END_ON='^state: pushed'
grep -q '^state: pushed .* as pisco-continue.db' $d/page-boot.txt && [ -s $db ] || fail "the page pushed no state ($d/page-boot.txt)"
echo "the page: booted, snapshotted and pushed $(du -k $db | cut -f1) KiB in $(secs $t) ms ($(grep -o 'snapshot [0-9T-]*-[0-9a-f]*: [0-9]* chunks.*' $d/page-boot.txt | head -1))"

# 2. Chrome again, the same profile: the page goes on from its file in OPFS
t=$(now)
page page-reload PAGE='state=continue&autosave=0' TYPE_ON='^memory: shared' TYPE_AT=12 \
  TYPE=$'echo "AGAIN $(cat note) X=$X in $(pwd)"\n' END_ON='^AGAIN written in the page'
grep -q '^AGAIN written in the page X=page in /tmp' $d/page-reload.txt || fail "the page did not go on from OPFS ($d/page-reload.txt)"
echo "the page again: went on from OPFS in $(secs $t) ms"

# 3. Node: the server's file, the shell as the page left it; a second file, a snapshot
t=$(now)
# (the console's input a process substitution that stays open and is not waited for, as in tests/snapshot.sh)
input() ({ printf '%s\n' 'echo "NODE_SEES $(cat /tmp/note) X=$X in $(pwd)"; echo "written in node" > /tmp/note2; echo NODE""_SNAP'; sleep 300; })
SW_STATE=$db SW_SNAPSHOT_ON=NODE_SNAP SW_CONSOLE=tty timeout 300 node web/run-node.mjs $img < <(input) > $d/node.txt 2>&1
out=$(tr -d '\r' < $d/node.txt)
grep -q '^pisco: snapshot .* read from the file in' <<< "$out" || fail "Node did not go on from the page's snapshot ($d/node.txt)"
grep -q '^NODE_SEES written in the page X=page in /tmp$' <<< "$out" || fail "Node did not find the page's shell ($d/node.txt)"
grep -q '^pisco: snapshot .* chunks of [0-9]* KiB' <<< "$out" || fail "Node took no snapshot ($d/node.txt)"
echo "Node: went on from the page's snapshot, snapshotted again, in $(secs $t) ms"

# 4. the page pulls Node's file and goes on from it
t=$(now)
page page-pull PAGE='state=continue&autosave=0&pull=1' TYPE_ON='^memory: shared' TYPE_AT=12 \
  TYPE=$'echo "PAGE_SEES $(cat note) + $(cat note2)"\n' END_ON='^PAGE_SEES written in the page \+ written in node'
grep -q '^PAGE_SEES written in the page + written in node' $d/page-pull.txt || fail "the page did not go on from Node's snapshot ($d/page-pull.txt)"
grep -q 'from node' $d/page-pull.txt || fail "the page's snapshot was not Node's ($d/page-pull.txt)"
node tools/state.mjs $db > $d/state.txt || fail "tools/state.mjs could not read $db"
[ "$(grep -c ' └ \| ● ' $d/state.txt)" -ge 2 ] || fail "the file does not hold two snapshots ($d/state.txt)"
echo "the page: pulled Node's snapshot and went on in $(secs $t) ms; $(head -1 $d/state.txt)"
