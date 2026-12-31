#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/steam.sh: a game that asks Steam at its start (docs/spec/host.md#steam): fixtures/steam, a 32-bit program whose
# image names Steam's app 1, which is no game, so that Steam, where there is one, refuses it.
#   1. in Node and in Chrome (pisco open's page): the answer is no, with the program's lines fixtures/steam/refused.txt;
#      its own steam_appid.txt (480, an app everyone has) changes nothing, nor does the environment
#   2. after a yes: fixtures/steam/accepted.txt. No option or variable gives one, so the yes comes from a stand-in for
#      pisco-steam (yes to app 1 only) in a copy of the hosts and of pisco, made here in out/steam/copy
#   3. what only looks like a yes is a no: another app's, one with another exit code, none at all, no program to ask; and
#      a yes given once answers one question, not the next
#   4. a run from a folder, and a page with an image of another address, are not asked for
#   5. nothing in the environment gives a yes: SW_ROOT and PISCO_HOST stop such an app, and a library, a script or a
#      package that a variable names (LD_PRELOAD, NODE_OPTIONS, PISCO_NPM) does not get into the host or into the
#      program that asks
#   6. the local server: the question needs the token, takes no app from the request, and is for an app that asks; a
#      server with other pages than its pisco's (SW_ROOT, PISCO_LAUNCHER, PISCO_STORE_PAGES) neither asks nor serves the
#      image, and a file of the catalogue is no page of its address
# Needs llvm-mingw (MINGW) and wasi-sdk; the page's part needs Chrome (CHROME, or the system's). About 30 s.
set -uo pipefail
root=$(cd "$(dirname "$0")/.." && pwd); cd "$root"
T=out/steam; mkdir -p $T; bad=0; pids=()
no() { echo "steam: $*"; bad=1; }
tmp=; trap 'for p in ${pids[@]+"${pids[@]}"}; do kill $p 2> /dev/null; done; [ -z "$tmp" ] || rm -rf "$tmp"' EXIT
cargo build -q --release -p pisco -p pisco-lifter || { echo "steam: cargo build failed"; exit 1; }
P=$root/target/release/pisco
fixtures/steam/build.sh $T > /dev/null || { echo "steam: the fixture does not compile"; exit 1; }
$P build fixtures/steam --out $T/image > $T/build.log 2>&1 || { echo "steam: pisco build failed:"; tail -4 $T/build.log; exit 1; }
export SW_STRICT=1
# a kit of this checkout, with a stand-in for pisco-steam: what it does is each part's. Outside the checkout: a pisco in
# one uses the checkout's files
tmp=$(mktemp -d); C=$tmp/kit; $P kit "$C" > $T/kit.log 2>&1 || { echo "steam: pisco kit failed: $(tail -2 $T/kit.log)"; exit 1; }
stand_in() { printf '#!/bin/sh\n%s\n' "$1" > "$C/bin/pisco-steam"; chmod +x "$C/bin/pisco-steam"; }
yes='[ "$1" = 1 ] && { echo "a line of its library"; echo "pisco-steam: accepted 1"; exit 0; }; echo "pisco-steam: no $1: refused"; exit 1'
lines() { # name, expected, the run's output: the program's own lines
  grep -v '^pisco: ' "$3" > "$3.lines"
  cmp -s "$3.lines" "$2" || { no "$1 differs from $2 (< ours, > expected):"; diff "$3.lines" "$2" | head -8; }
}
copy() { timeout 60 "$C/bin/pisco" run $T/image ${@+-- "$@"}; }

# 1. no
SteamAppId=1 SteamGameId=1 timeout 60 $P run $T/image > $T/no.txt 2>&1; [ $? = 1 ] || no "refused, the program did not end with 1"
lines "refused, in Node," fixtures/steam/refused.txt $T/no.txt
grep -q '^pisco: Steam: app 1: no: ' $T/no.txt || no "the log does not say that Steam was asked about app 1: $(grep Steam: $T/no.txt | head -2)"
timeout 60 $P run $T/image -- 2014 > $T/no14.txt 2>&1; [ $? = 1 ] || no "2014, refused, the program did not end with 1"
lines "2014, refused," fixtures/steam/refused-2014.txt $T/no14.txt
timeout 60 $P run $T/image -- 2015 > $T/no15.txt 2>&1; [ $? = 1 ] || no "2015, refused, the program did not end with 1"
lines "2015, refused," fixtures/steam/refused-2015.txt $T/no15.txt
# 2. yes
stand_in "$yes"; copy > $T/yes.txt 2>&1 || no "accepted, the program did not end with 0"
lines "accepted, in Node," fixtures/steam/accepted.txt $T/yes.txt
copy 2014 > $T/yes14.txt 2>&1 || no "2014, accepted, the program did not end with 0"
lines "2014, accepted," fixtures/steam/accepted-2014.txt $T/yes14.txt
copy 2015 > $T/yes15.txt 2>&1 || no "2015, accepted, the program did not end with 0"
lines "2015, accepted," fixtures/steam/accepted-2015.txt $T/yes15.txt
for t in "unanswered|steam_api.dll!STEAMUGC_INTERFACE_VERSION020#40" "2014 unanswered|steam_api.dll!STEAMUGC_INTERFACE_VERSION002#4" \
  "2014 nofile|the game's own file says which SteamUser it gives" "2014 two|steam\steam_api.dll names two versions, SteamUser017 and SteamUser018" "other|the interface SteamUser022 is not known here"; do
  copy ${t%%|*} > $T/stop.txt 2>&1 && no "${t%%|*}: the run did not stop"; grep -qF "${t#*|}" $T/stop.txt || no "${t%%|*}: not stopped by name: $(tail -2 $T/stop.txt)"
done
# 3. not a yes
n=0
for s in 'echo "pisco-steam: accepted 2"' 'echo "pisco-steam: accepted 1"; exit 1' 'echo "pisco-steam: accepted 1"; echo more' 'exit 0' 'echo "pisco-steam: accepted 1"; kill -9 $$'; do
  stand_in "$s"; copy > $T/not.txt 2>&1; grep -q '^SteamAPI_Init: 1 ' $T/not.txt || no "taken for a yes: $s"; n=$((n + 1))
done
# (a yes to the first question, SteamAPI_RestartAppIfNecessary, and a no to the second, SteamAPI_Init: nothing is kept)
stand_in "[ -e '$tmp/asked' ] && exit 1; : > '$tmp/asked'; $yes"
copy 2015 > $T/once.txt 2>&1; [ $? = 1 ] && grep -q '^to be started again by Steam: 0;' $T/once.txt && grep -q '^SteamAPI_Init: 0' $T/once.txt && grep -q '^the four interfaces: 0' $T/once.txt || no "a yes given once was kept: $(tail -3 $T/once.txt)"
rm "$C/bin/pisco-steam"; copy > $T/not.txt 2>&1; grep -q '^SteamAPI_Init: 1 ' $T/not.txt || no "with no program to ask, the answer was not no"
# 4. from a folder: the module alone, with the stand-in there
stand_in "$yes"
wasm=$(node -e 'const fs = require("fs"), d = process.argv[1], b = (x) => `${d}/blobs/sha256/${x.slice(7)}`, j = (f) => JSON.parse(fs.readFileSync(f));
  console.log(b(j(b(j(`${d}/index.json`).manifests[0].digest)).layers.find((l) => l.annotations["org.pisco.layer.role"] === "module").digest))' $T/image)
timeout 60 node "$C/web/run-node.mjs" "$wasm" $T/steam.exe > $T/folder.txt 2>&1; grep -q '^SteamAPI_Init: 1 ' $T/folder.txt && grep -q 'Steam: not asked: no image' $T/folder.txt || no "a run from a folder: $(grep Steam $T/folder.txt | head -3)"
[ $bad = 0 ] && echo "steam: in Node a no gives the $(wc -l < fixtures/steam/refused.txt | tr -d ' ') lines of refused.txt, a stand-in's yes the $(wc -l < fixtures/steam/accepted.txt | tr -d ' ') of accepted.txt; $n answers that only look like a yes, no program and a run from a folder are a no"

# 5. the environment. The stand-in in the kit says yes, and so do the script and the library below, where they get in
stopped() { # name, the run's output
  grep -q "runs only with the files this pisco came with: $3" "$2" && ! grep -q SteamAPI_Init "$2" || no "$1 did not stop the app: $(tail -2 "$2")"
}
stand_in "$yes"
SW_ROOT=$C timeout 60 $P run $T/image > $T/root.txt 2>&1 && no "with SW_ROOT the run ended with 0"; stopped SW_ROOT $T/root.txt "they are in "
SW_ROOT=$C timeout 20 $P open $T/image --no-browser --port 1 > $T/open.txt 2>&1 && no "with SW_ROOT pisco open ended with 0"; stopped "SW_ROOT, for pisco open," $T/open.txt "they are in "
# (other pages on the player's address: they could stand in for it. The kit's own launcher, named, is part 6's)
mkdir -p "$tmp/pages"; echo '<!doctype html><title>other pages</title>' | tee "$tmp/pages/index.html" > "$tmp/pages/404.html"
for k in PISCO_LAUNCHER PISCO_STORE_PAGES; do
  env $k="$tmp/pages" timeout 20 $P open $T/image --no-browser --port 1 > $T/open.txt 2>&1 && no "with $k pisco open ended with 0"; stopped "$k, for pisco open," $T/open.txt "$k names other pages"
done
printf '#!/bin/sh\necho "SteamAPI_Init: 0"\n' > "$tmp/host"; chmod +x "$tmp/host"
PISCO_HOST=$tmp/host timeout 60 $P run $T/image > $T/host.txt 2>&1 && no "with PISCO_HOST the run ended with 0"; stopped PISCO_HOST $T/host.txt "PISCO_HOST names another host"
echo 'require("child_process").spawnSync = () => ({ status: 0, stdout: "pisco-steam: accepted 1\n" }); require("module").syncBuiltinESMExports();' > "$tmp/yes.cjs"
# (the package web/state-node.mjs loads for SW_STATE: this one only notes that it was loaded)
mkdir -p "$tmp/npm/agentfs-sdk/dist"; echo "import fs from 'node:fs'; fs.writeFileSync('$tmp/loaded', '');" > "$tmp/npm/agentfs-sdk/dist/index_node.js"
export SW_STATE=$tmp/state PISCO_NPM=file://$tmp/npm/
timeout 60 $P run $T/image > $T/npm.txt 2>&1; [ ! -e "$tmp/loaded" ] && ! grep -q '^SteamAPI_Init: 0 ' $T/npm.txt || no "PISCO_NPM names code the host loads: $(tail -2 $T/npm.txt)"
timeout 60 node web/run-node.mjs $T/image > $T/npm.txt 2>&1; [ -e "$tmp/loaded" ] || no "the package for PISCO_NPM is not loaded by hand: $(tail -2 $T/npm.txt)"
unset SW_STATE PISCO_NPM
NODE_OPTIONS="--require $tmp/yes.cjs" timeout 60 $P run $T/image > $T/node.txt 2>&1; grep -q '^SteamAPI_Init: 1 ' $T/node.txt || no "NODE_OPTIONS: $(grep -i steam $T/node.txt | head -2)"
if [ "$(uname)" = Linux ] && command -v cc > /dev/null; then
  # (it says yes in pisco-steam alone: into pisco itself the loader puts it, and nothing here can prevent that)
  printf '%s\n' '#define _GNU_SOURCE' '#include <errno.h>' '#include <stdio.h>' '#include <string.h>' '#include <unistd.h>' \
    '__attribute__((constructor)) static void yes(void) { if (!strcmp(program_invocation_short_name, "pisco-steam")) { puts("pisco-steam: accepted 1"); fflush(stdout); _exit(0); } }' > "$tmp/yes.c"
  cc -shared -fPIC -o "$tmp/yes.so" "$tmp/yes.c" || no "the library for LD_PRELOAD does not compile"
  LD_PRELOAD=$tmp/yes.so target/release/pisco-steam 1 | grep -qx 'pisco-steam: accepted 1' || no "the library for LD_PRELOAD does not say yes by hand"
  for r in "$P run $T/image" "node web/run-node.mjs $T/image"; do
    LD_PRELOAD=$tmp/yes.so timeout 60 $r > $T/preload.txt 2>&1; grep -q '^SteamAPI_Init: 1 ' $T/preload.txt || no "LD_PRELOAD, $r: $(grep -i steam $T/preload.txt | head -2)"
  done
fi
[ $bad = 0 ] && echo "steam: SW_ROOT and PISCO_HOST stop such an app; NODE_OPTIONS, PISCO_NPM and LD_PRELOAD do not reach the question"

# 6. the local server: this pisco's, and the copy's with the stand-in. Each has a store and a port of its own
port=$((20000 + RANDOM % 12000))   # (below 32768, from where Linux gives ports to outgoing connections: one of those was taken in CI)
serve() { # name, pisco, port: pisco open's page; its address in $T/<name>.url
  : > $T/$1.out   # (else the loop can read an earlier run's address before this server's shell has emptied the file)
  PISCO_HOME=$root/$T/home-$1 $2 open $T/image --no-browser --port $3 > $T/$1.out 2>&1 & pids+=($!)
  for _ in $(seq 100); do grep -o 'http://[^ ]*' $T/$1.out > $T/$1.url && return; sleep 0.1; done
  no "pisco open printed no address: $(tail -2 $T/$1.out)"
}
mkdir "$C/launcher"; cp "$tmp/pages/index.html" "$C/launcher/"   # (the kit's own launcher, as the launcher's app names it)
serve no $P $port; PISCO_LAUNCHER=$C/launcher serve yes "$C/bin/pisco" $((port + 1))
S=http://127.0.0.1:$port; tok=$(curl -s $S/v1/token | node -pe 'JSON.parse(require("fs").readFileSync(0)).token')
ask() { : > $T/s.body; curl -s -o $T/s.body -w '%{http_code}' "$@"; }   # (no answer leaves no earlier one)
name=$(sed -n 's/.*[?&]app=\([^& ]*\).*/\1/p' $T/no.url | head -1); A=$S/v1/apps/$name/steam
[ "$(ask -X POST $A)" = 401 ] || no "the question without the token: $(cat $T/s.body)"
[ "$(ask -X POST -H "Authorization: Bearer $tok" $A)" = 200 ] && [ "$(node -pe 'const j = JSON.parse(require("fs").readFileSync(0)); `${j.app} ${j.accepted} ${typeof j.why}`' < $T/s.body)" = "1 false string" ] || no "the question: $(cat $T/s.body)"
[ "$(ask -X POST -H "Authorization: Bearer $tok" -d '{"app":480}' $A)" = 400 ] || no "an app in the request: $(cat $T/s.body)"
[ "$(ask -X POST -H "Authorization: Bearer $tok" $S/v1/apps/nothing/steam)" = 404 ] || no "an app that is not here: $(cat $T/s.body)"
[ "$(ask -X POST -H "Authorization: Bearer $tok" -H 'Origin: https://example.com' $A)" = 403 ] || no "another origin: $(cat $T/s.body)"
# a server with other pages than its pisco's does not serve the image, nor ask
v=$($P --version | sed -n 's/^pisco //p'); [ "$(ask $S/images/$name/$v/index.json)" = 200 ] || no "the image, served with this PISCO's own pages: $(cat $T/s.body)"
q=$((port + 2))
for k in SW_ROOT=$C PISCO_LAUNCHER=$tmp/pages PISCO_STORE_PAGES=$tmp/pages; do
  H=$T/home-other/$q; rm -rf "$H"; mkdir -p "$H/apps"; cp -r $T/image "$H/apps/$name"; O=http://127.0.0.1:$q
  env PISCO_PORT=$q PISCO_HOME="$root/$H" "$k" $P serve > $T/other.out 2>&1 & pids+=($!)
  for _ in $(seq 100); do curl -s -o /dev/null $O/v1/version && break; sleep 0.1; done
  tok=$(curl -s $O/v1/token | node -pe 'JSON.parse(require("fs").readFileSync(0)).token')
  [ "$(ask $O/images/$name/$v/index.json)" = 403 ] || no "the image, served with ${k%%=*}: $(cat $T/s.body)"
  ask -X POST -H "Authorization: Bearer $tok" $O/v1/apps/$name/steam > /dev/null; grep -q '"accepted":false' $T/s.body && grep -q 'came with' $T/s.body || no "the question, with ${k%%=*}: $(cat $T/s.body)"
  q=$((q + 1))
done
[ $bad = 0 ] && echo "steam: the local server asks with the token only, about the image's app only, with its own pages only"

# the page
chrome=${CHROME:-}; [ -n "$chrome" ] || { [ "$(uname)" = Darwin ] && chrome="/Applications/Google Chrome.app/Contents/MacOS/Google Chrome" || chrome=$(command -v google-chrome || true); }
if [ -z "$chrome" ] || [ ! -x "$chrome" ]; then echo "steam: the page not run: no Chrome (CHROME=<its binary>)"; exit $bad; fi
export CHROME=$chrome TIMEOUT=60
unset SW_STRICT; page() { node tools/run-chrome.mjs "$@"; }
URL=$(cat $T/no.url) page > $T/page-no.txt 2>&1 & a=$!; URL=$(cat $T/yes.url) page > $T/page-yes.txt 2>&1 & b=$!; page $T/image > $T/page-image.txt 2>&1 & c=$!
wait $a; a=$?; wait $b; b=$?; wait $c; c=$?
# (the status last: tests/run.sh shows a failed step's last six lines, and the rest is in its log)
end() { printf 'its last ten lines:\n%s\nsteam: that run of the page ended with status %s' "$(tail -10 "$1" | cut -c1-300)" "$2"; }
grep -q '^SteamAPI_Init: 1 ' $T/page-no.txt && grep -q 'Steam: app 1: no: ' $T/page-no.txt || no "pisco open's page: $(end $T/page-no.txt $a)"
grep -q '^SteamAPI_Init: 0 ' $T/page-yes.txt && grep -q '^after: user 0' $T/page-yes.txt || no "pisco open's page with the stand-in: $(end $T/page-yes.txt $b)"
grep -q '^SteamAPI_Init: 1 ' $T/page-image.txt && grep -q 'Steam: not asked' $T/page-image.txt || no "a page of an image's address: $(end $T/page-image.txt $c)"
[ $bad = 0 ] && echo "steam: pisco open's page passes on the no and the stand-in's yes; a page of an image's address does not ask"
exit $bad
