#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/run.sh sync: a machine's state file on several devices through a Turso sync server on this machine
# (out/tools/tursodb --sync-server: tools/setup-turso.sh; docs/research/state-sync.md). On a fresh database:
# tests/sync.mjs (two replicas in Node: what a push carries, two branches from one snapshot, an app's saves on both,
# an S0 file imported);
# then the test kernel (fixtures/microvm-hello) snapshotted by one device with SW_STATE_URL and gone on from by another
# to its end, and a branch made from the same snapshot listed by the next run. Then the round trip a state must make
# to stay portable: the server's state exported as one plain .db (tools/state.mjs export), read by SQLite and agentfs,
# gone on from and snapshotted offline, made a replica again (SW_STATE_URL), and its new snapshot on the server. Then
# the page's replica in headless Chrome, and the plain export opened in the page's OPFS (tests/sync-page.mjs).
set -uo pipefail
root=$(cd "$(dirname "$0")/.." && pwd); cd "$root"
d=out/sync-test; rm -rf $d; mkdir -p $d
fail() { echo "$*"; exit 1; }
port=$((8600 + RANDOM % 300))
# (the server as the page meets it: below tools/serve.mjs, which starts tursodb and proxies /sync/ to it; a database
# for each part, $url/<name>)
mkdir -p $d/server; node tools/serve.mjs $port web --sync $d/server/ > $d/server.log 2>&1 < /dev/null & server=$!
trap 'kill $server 2>/dev/null' EXIT
for i in $(seq 50); do grep -q 'a sync server' $d/server.log && (exec 3<> /dev/tcp/127.0.0.1/$port) 2> /dev/null && break; sleep 0.1; done
url=http://127.0.0.1:$port/sync/db

timeout 300 node tests/sync.mjs $d/two $url/two > $d/two.txt 2>&1 || fail "$(grep FAIL $d/two.txt || tail -3 $d/two.txt) ($d/two.txt)"
grep -v '^ok$' $d/two.txt

# ---- the test kernel: device a snapshots it, device b goes on from the server's copy ----
h=${HELLO:-out/microvm-hello}
if [ -x "$h/hello" ] || fixtures/microvm-hello/build.sh $h > $d/hello-build.log 2>&1; then
  [ -f $h/wasm/app.wasm ] || tools/build-app.sh $h/hello $h/wasm > $d/hello-lift.log 2>&1 || fail "the test kernel did not build ($d/hello-lift.log)"
  run() { SW_STATE_URL=$url/hello timeout 120 node web/run-node.mjs $h/wasm/app.wasm $h/hello; }
  SW_STATE=$d/a.db SW_STATE_DEVICE=a SW_SNAPSHOT_ON="task A: first run" run > $d/a.txt 2>&1
  grep -q '^pisco: pushed to ' $d/a.txt || fail "device a pushed no snapshot ($d/a.txt)"
  SW_STATE=$d/b.db SW_STATE_DEVICE=b run > $d/b.txt 2> $d/b.err
  grep -q '^pisco: snapshot .* read from the file in' $d/b.err || fail "device b did not go on from a's snapshot ($d/b.err)"
  cmp -s <(tr -d '\r' < $d/b.txt) fixtures/microvm-hello/expected.txt || fail "device b, gone on from a's snapshot, printed otherwise ($d/b.txt)"
  first=$(sed -n 's/^pisco: snapshot \([0-9T]*-[0-9a-f]*\): .*/\1/p' $d/a.txt)
  # two branches from that snapshot: b goes on from it and snapshots later, then a goes on from it too (SW_SNAPSHOT_AT)
  # (a snapshot asked for by SW_SNAPSHOT_ON is taken at the machine's next poll, and this kernel may end first: tried
  # again up to three times)
  branch() { for i in 1 2 3; do SW_STATE=$d/$1.db SW_STATE_DEVICE=$1 SW_SNAPSHOT_AT=$first SW_SNAPSHOT_ON="task B: first run" run > $d/${1}2.txt 2>&1; grep -q '^pisco: pushed to' $d/${1}2.txt && return; done; fail "device $1 took no snapshot from $first ($d/${1}2.txt)"; }
  branch b; branch a
  SW_STATE=$d/c.db SW_STATE_DEVICE=c run > $d/c.txt 2> $d/c.err
  grep -q 'has 2 branches' $d/c.err || fail "a third device does not see the two branches ($d/c.err)"
  [ "$(grep -c "parts at $first" $d/c.err)" = 1 ] || fail "the branches do not part at $first ($d/c.err)"
  sent=$(sed -n 's/^pisco: pushed to .*: \([0-9.]* MiB\) .*/\1/p' $d/a.txt)
  echo "test kernel: snapshotted by device a (pushed $sent), gone on to its end by device b; two branches from it, both listed by device c"

  # ---- the server's state as one plain .db, gone on from offline, and back to the server ----
  SW_STATE_URL=$url/hello node tools/state.mjs export $d/x.db $d/plain.db > $d/export.txt 2>&1 || fail "no export ($d/export.txt)"
  ls $d/plain.db-* > /dev/null 2>&1 && fail "the export has files beside it: $(ls $d/plain.db-*)"
  # (SQLite itself: the sqlite3 shell, or Python's module where there is none)
  sql() { if command -v sqlite3 > /dev/null; then sqlite3 $d/plain.db "$1"; else python3 -I -c 'import sqlite3, sys; [print("|".join(map(str, r))) for r in sqlite3.connect(sys.argv[1]).execute(sys.argv[2])]' $d/plain.db "$1"; fi; }
  [ "$(sql 'PRAGMA integrity_check')" = ok ] || fail "SQLite finds the export broken"
  [ -z "$(sql "SELECT name FROM sqlite_master WHERE name LIKE 'turso_%'")" ] || fail "the export keeps sync's tables: $(sql "SELECT name FROM sqlite_master WHERE name LIKE 'turso_%'")"
  snaps=$(sql "SELECT count(*) FROM fs_dentry d JOIN fs_dentry p ON d.parent_ino = p.ino WHERE p.name = 'snapshots'")
  if [ -x out/tools/agentfs ]; then
    out/tools/agentfs fs $d/plain.db ls 2>/dev/null | grep -q '^f machine/snapshots/' || fail "agentfs fs ls does not list the export's snapshots"
    out/tools/agentfs timeline $d/plain.db 2>/dev/null | grep -q snapshot || fail "agentfs timeline does not read the export's log"
    tools="SQLite and agentfs (fs ls, timeline) read it"
    if [ -e /dev/fuse ] && command -v fusermount3 > /dev/null; then   # mounted: a chunk file gunzips to its name
      m=$d/mnt; mkdir -p $m; (timeout 20 out/tools/agentfs mount -f $d/plain.db $m > $d/mount.log 2>&1 &)
      for i in $(seq 50); do [ -d $m/machine/chunks ] && break; sleep 0.1; done
      c=$(ls $m/machine/chunks 2>/dev/null | head -1)
      [ -n "$c" ] && [ "$(zcat $m/machine/chunks/$c | sha256sum | cut -c1-64)" = "$c" ] || { fusermount3 -u $m 2>/dev/null; fail "agentfs mount does not show the export's chunks ($d/mount.log)"; }
      fusermount3 -u $m; tools="SQLite and agentfs (fs ls, timeline, mount) read it"
    fi
  else tools="SQLite reads it (no out/tools/agentfs)"; fi
  for i in 1 2 3; do
    SW_STATE=$d/plain.db SW_STATE_DEVICE=offline SW_SNAPSHOT_AT=$first SW_SNAPSHOT_ON="task B: first run" timeout 120 node web/run-node.mjs $h/wasm/app.wasm $h/hello > $d/offline.txt 2>&1
    off=$(sed -n 's/^pisco: snapshot \([0-9T]*-[0-9a-f]*\): .*/\1/p' $d/offline.txt); [ -n "$off" ] && break
  done
  [ -n "$off" ] || fail "no snapshot offline in the export ($d/offline.txt)"
  grep -q 'pushed to' $d/offline.txt && fail "the offline run pushed"
  SW_STATE=$d/plain.db SW_STATE_DEVICE=back run > $d/back.txt 2> $d/back.err
  grep -q "is now a replica of $url/hello" $d/back.err || fail "the export did not become a replica again ($d/back.err)"
  grep -q "^pisco: snapshot $off .* read from the file in" $d/back.err || fail "the replica did not go on from the offline snapshot $off ($d/back.err)"
  SW_STATE_URL=$url/hello node tools/state.mjs branches $d/z.db > $d/z.txt 2>&1
  grep -q "^$off .* by offline" $d/z.txt || fail "the offline snapshot $off did not reach the server ($d/z.txt)"
  echo "the server's state exported as one plain .db ($snaps snapshots; $tools), a snapshot taken in it offline, the file a replica again and that snapshot on the server"
fi

if command -v google-chrome > /dev/null; then
  timeout 200 node tests/sync-page.mjs $d/page $url/two $([ -f $d/plain.db ] && echo $d/plain.db) > $d/page.txt 2>&1 || fail "$(grep FAIL $d/page.txt || tail -3 $d/page.txt) ($d/page.txt)"
  cat $d/page.txt
else echo "no google-chrome: the page's replica not checked"; fi
