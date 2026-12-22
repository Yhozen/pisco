#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/run.sh saves: an app's saves in its state file (web/state.mjs, docs/research/game-state.md). fixtures/saves, a
# Windows x64 program that counts its runs in S:\ and in its own folder (the last file still open as it quits), run
# with SW_SAVES (a folder) and then with SW_STATE (an AgentFS file): each run must find what the one before kept, and
# the file must hold the saves as files under /saves/saves/. Without
# SW_STATE a run loads none of the state code (tests/loaded.mjs sees every module loaded).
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
await walk("/saves"); console.log(out.join(" "));' "$root/out/npm/node_modules/agentfs-sdk/dist/index_node.js" "$db"; }
got=$(list)
[ "$got" = "/saves/saves/game/runs.txt=2 /saves/saves/pls/notes/run-2.txt=2 /saves/saves/pls/runs.txt=2" ] || fail "the state file holds otherwise: $got"
echo "SW_SAVES and SW_STATE: two runs each, the second finds the first's files (S:\\, its own folder, a file it deleted gone); in $db: $got"

# ---- off means off: without SW_STATE no state code is loaded, with it on both threads (the hook sees it) ----
loads() { rm -f $d/loaded.txt; PISCO_LOADED=$d/loaded.txt timeout 120 node --import ./tests/loaded.mjs web/run-node.mjs $d/wasm/app.wasm $d/game/saves.exe > /dev/null 2>&1; [ -s $d/loaded.txt ] || fail "no module was seen loading (tests/loaded.mjs)"; }
SW_SAVES=$d/folder loads
if grep -E '/web/(state-node|state)\.mjs$' $d/loaded.txt; then fail "a run without SW_STATE loaded the state code above (web/run-node.mjs must import it only with SW_STATE)"; fi
SW_STATE=$db loads; n=$(grep -cE '/web/(state-node|state)\.mjs$' $d/loaded.txt)
[ "$n" -ge 4 ] || fail "with SW_STATE the hook did not see the state code load on both threads ($n, $d/loaded.txt)"
echo "without SW_STATE no state code loaded, with it on both threads"
