#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/run.sh saves: an app's saves in its state file (web/state.mjs, docs/research/game-state.md). fixtures/saves, a
# Windows x64 program that counts its runs in S:\ and in its own folder (the last file still open as it quits), run
# with SW_SAVES (a folder) and then with SW_STATE (an AgentFS file): each run must find what the one before kept, and
# the file must hold the saves as files under /saves/saves/. The test kernel's snapshot (fixtures/microvm-hello) goes
# into the same file and on from it, and the app still counts on. Then, with Chrome, the page pulls the file from the
# server, runs the app on it (&state=1) and pushes it back, and Node goes on counting from what the page kept.
set -uo pipefail
root=$(cd "$(dirname "$0")/.." && pwd); cd "$root"
d=out/saves; mkdir -p $d
[ -f out/npm/node_modules/agentfs-sdk/dist/index_node.js ] || { echo "no AgentFS SDK in out/npm (tools/setup-agentfs.sh): nothing checked"; exit 0; }
fail() { echo "$*"; exit 1; }
fixtures/saves/build.sh $d > $d/build.log 2>&1 || fail "fixtures/saves did not compile ($d/build.log)"
tools/build-app.sh $d/game/saves.exe $d/wasm > $d/lift.log 2>&1 || fail "fixtures/saves did not build ($d/lift.log)"
run() { timeout 120 node web/run-node.mjs $d/wasm/app.wasm $d/game/saves.exe 2>&1; }
want() { # the run's number, what it printed
  [[ "$2" == "saves: run $1 (S:\\runs.txt said $(($1 - 1)), runs.txt in its folder $(($1 - 1)); the run before's note "* ]] || fail "run $1 printed otherwise: $2"
}

# ---- a folder (SW_SAVES), as before ----
rm -rf $d/folder; for i in 1 2; do want $i "$(SW_SAVES=$d/folder run)"; done
[ "$(cat $d/folder/@game/runs.txt)" = 2 ] && [ -f $d/folder/notes/run-2.txt ] && [ ! -e $d/folder/notes/run-1.txt ] || fail "SW_SAVES: the folder holds otherwise: $(cd $d/folder && find . -type f)"

# ---- the state file (SW_STATE) ----
db=$d/states/pisco-saves.db; rm -rf $d/states; mkdir -p $d/states
for i in 1 2; do want $i "$(SW_STATE=$db run)"; done
list() { node --input-type=module -e '
const sdk = await import(process.argv[1]); const afs = await sdk.AgentFS.open({ path: process.argv[2] }); const out = [];
const walk = async (dir) => { for (const e of await afs.fs.readdirPlus(dir)) { const p = `${dir}/${e.name}`; if (e.stats.isDirectory()) await walk(p); else out.push(`${p}=${new TextDecoder().decode(await afs.fs.readFile(p)).trim()}`); } };
await walk("/saves"); let snaps = []; try { snaps = await afs.fs.readdir("/machine/snapshots"); } catch {}
console.log(out.join(" "), `snapshots=${snaps.length}`);' "$root/out/npm/node_modules/agentfs-sdk/dist/index_node.js" "$db"; }
got=$(list)
[ "$got" = "/saves/saves/game/runs.txt=2 /saves/saves/pls/notes/run-2.txt=2 /saves/saves/pls/runs.txt=2 snapshots=0" ] || fail "the state file holds otherwise: $got"
echo "SW_SAVES and SW_STATE: two runs each, the second finds the first's files (S:\\, its own folder, a file it deleted gone); in $db: $got"

# ---- a machine's snapshot in the same file ----
h=out/microvm-hello
if [ -x "$h/hello" ] || fixtures/microvm-hello/build.sh $h > $d/hello-build.log 2>&1; then
  tools/build-app.sh $h/hello $h/wasm > $d/hello-lift.log 2>&1 || fail "the test kernel did not build ($d/hello-lift.log)"
  SW_STATE=$db SW_SNAPSHOT_ON="timer: 3 ticks" timeout 120 node web/run-node.mjs $h/wasm/app.wasm $h/hello > $d/hello1.txt 2>&1
  SW_STATE=$db timeout 120 node web/run-node.mjs $h/wasm/app.wasm $h/hello > $d/hello2.txt 2> $d/hello2.err
  grep -q '^pisco: snapshot .* read from the file in' $d/hello2.err && tr -d '\r' < $d/hello2.txt | grep -q '^microvm-hello: done' || fail "the test kernel did not go on from the shared file ($d/hello2.err)"
  want 3 "$(SW_STATE=$db run)"
  got=$(list); [[ "$got" == *"pls/runs.txt=3 snapshots=1" ]] || fail "after the snapshot, the state file holds otherwise: $got"
  echo "the test kernel's snapshot in the same file went on to its end in another process, and the app counted on (run 3)"
  n=3
else n=2; echo "no gcc for the test kernel: no machine in the shared file"; fi

# ---- the page: the same file pulled from the server, the app run on it, pushed back ----
if command -v google-chrome > /dev/null; then
  STATES=$d/states PAGE='state=1&pull=1&push=1' TIMEOUT=180 node tools/run-chrome.mjs $d/wasm/app.wasm $d/game/saves.exe > $d/chrome.txt 2>&1
  line=$(grep '^saves: run' $d/chrome.txt | head -1); n=$((n + 1)); want $n "$line"
  grep -q "^state: pushed .*pisco-saves.db" $d/chrome.txt || fail "the page did not push the file back ($d/chrome.txt)"
  n=$((n + 1)); want $n "$(SW_STATE=$db run)"
  echo "Chrome: the page pulled $db, its run was $((n - 1)), it pushed the file back, and Node's next run was $n"
else echo "no google-chrome: the page not checked"; fi
