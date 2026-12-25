#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/steam.sh: a game that asks Steam at its start (docs/spec/host.md#steam): fixtures/steam, a 32-bit program whose
# image names Steam's app 1, which is no game, so that Steam, where there is one, refuses it.
#   1. in Node and in Chrome (pisco open's page): the answer is no, with the program's lines fixtures/steam/refused.txt;
#      its own steam_appid.txt (480, an app everyone has) changes nothing, nor does the environment
#   2. after a yes: fixtures/steam/accepted.txt. No option or variable gives one, so the yes comes from a stand-in for
#      pisco-steam (yes to app 1 only) in a copy of the hosts and of pisco, made here in out/steam/copy
#   3. what only looks like a yes is a no: another app's, one with another exit code, none at all, no program to ask
#   4. a run from a folder, and a page with an image of another address, are not asked for
#   5. the local server: the question needs the token, takes no app from the request, and is for an app that asks
# Needs llvm-mingw (MINGW) and wasi-sdk; the page's part needs Chrome (CHROME, or the system's). About 30 s.
set -uo pipefail
root=$(cd "$(dirname "$0")/.." && pwd); cd "$root"
T=out/steam; mkdir -p $T; bad=0; pids=()
no() { echo "steam: $*"; bad=1; }
trap 'for p in ${pids[@]+"${pids[@]}"}; do kill $p 2> /dev/null; done' EXIT
cargo build -q --release -p pisco -p pisco-lifter || { echo "steam: cargo build failed"; exit 1; }
P=$root/target/release/pisco
fixtures/steam/build.sh $T > /dev/null || { echo "steam: the fixture does not compile"; exit 1; }
$P build fixtures/steam --out $T/image > $T/build.log 2>&1 || { echo "steam: pisco build failed:"; tail -4 $T/build.log; exit 1; }
export SW_STRICT=1
# the hosts and pisco again, with a stand-in for pisco-steam: what it does is each part's
C=$root/$T/copy; rm -rf "$C"; mkdir -p "$C/bin"; cp -r web "$C/web"; cp $P "$C/bin/pisco"
stand_in() { printf '#!/bin/sh\n%s\n' "$1" > "$C/bin/pisco-steam"; chmod +x "$C/bin/pisco-steam"; }
yes='[ "$1" = 1 ] && { echo "a line of its library"; echo "pisco-steam: accepted 1"; exit 0; }; echo "pisco-steam: no $1: refused"; exit 1'
lines() { # name, expected, the run's output: the program's own lines
  grep -v '^pisco: ' "$3" > "$3.lines"
  cmp -s "$3.lines" "$2" || { no "$1 differs from $2 (< ours, > expected):"; diff "$3.lines" "$2" | head -8; }
}
copy() { timeout 60 node "$C/web/run-node.mjs" $T/image "$@"; }

# 1. no
SteamAppId=1 SteamGameId=1 timeout 60 $P run $T/image > $T/no.txt 2>&1; [ $? = 1 ] || no "refused, the program did not end with 1"
lines "refused, in Node," fixtures/steam/refused.txt $T/no.txt
grep -q '^pisco: Steam: app 1: no: ' $T/no.txt || no "the log does not say that Steam was asked about app 1: $(grep Steam: $T/no.txt | head -2)"
# 2. yes
stand_in "$yes"; copy > $T/yes.txt 2>&1 || no "accepted, the program did not end with 0"
lines "accepted, in Node," fixtures/steam/accepted.txt $T/yes.txt
for t in "unanswered|steam_api.dll!ISteamUGC#40" "other|the interface SteamUser022 is not known here"; do
  copy ${t%%|*} > $T/stop.txt 2>&1 && no "${t%%|*}: the run did not stop"; grep -qF "${t#*|}" $T/stop.txt || no "${t%%|*}: not stopped by name: $(tail -2 $T/stop.txt)"
done
# 3. not a yes
n=0
for s in 'echo "pisco-steam: accepted 2"' 'echo "pisco-steam: accepted 1"; exit 1' 'echo "pisco-steam: accepted 1"; echo more' 'exit 0' 'echo "pisco-steam: accepted 1"; kill -9 $$'; do
  stand_in "$s"; copy > $T/not.txt 2>&1; grep -q '^SteamAPI_Init: 1 ' $T/not.txt || no "taken for a yes: $s"; n=$((n + 1))
done
rm "$C/bin/pisco-steam"; copy > $T/not.txt 2>&1; grep -q '^SteamAPI_Init: 1 ' $T/not.txt || no "with no program to ask, the answer was not no"
# 4. from a folder: the module alone, with the stand-in there
stand_in "$yes"
wasm=$(node -e 'const fs = require("fs"), d = process.argv[1], b = (x) => `${d}/blobs/sha256/${x.slice(7)}`, j = (f) => JSON.parse(fs.readFileSync(f));
  console.log(b(j(b(j(`${d}/index.json`).manifests[0].digest)).layers.find((l) => l.annotations["org.pisco.layer.role"] === "module").digest))' $T/image)
timeout 60 node "$C/web/run-node.mjs" "$wasm" $T/steam.exe > $T/folder.txt 2>&1; grep -q '^SteamAPI_Init: 1 ' $T/folder.txt && grep -q 'Steam: not asked: no image' $T/folder.txt || no "a run from a folder: $(grep Steam $T/folder.txt | head -3)"
[ $bad = 0 ] && echo "steam: in Node a no gives the $(wc -l < fixtures/steam/refused.txt | tr -d ' ') lines of refused.txt, a stand-in's yes the $(wc -l < fixtures/steam/accepted.txt | tr -d ' ') of accepted.txt; $n answers that only look like a yes, no program and a run from a folder are a no"

# 5. the local server: this pisco's, and the copy's with the stand-in. Each has a store and a port of its own
port=$((20000 + RANDOM % 20000))
serve() { # name, pisco, port: pisco open's page; its address in $T/<name>.url
  PISCO_HOME=$root/$T/home-$1 SW_ROOT=$root $2 open $T/image --no-browser --port $3 > $T/$1.out 2>&1 & pids+=($!)
  for _ in $(seq 100); do grep -o 'http://[^ ]*' $T/$1.out > $T/$1.url && return; sleep 0.1; done
  no "pisco open printed no address: $(tail -2 $T/$1.out)"
}
serve no $P $port; serve yes "$C/bin/pisco" $((port + 1))
S=http://127.0.0.1:$port; tok=$(curl -s $S/v1/token | node -pe 'JSON.parse(require("fs").readFileSync(0)).token')
ask() { curl -s -o $T/s.body -w '%{http_code}' "$@"; }
name=$(sed -n 's/.*[?&]app=\([^& ]*\).*/\1/p' $T/no.url | head -1); A=$S/v1/apps/$name/steam
[ "$(ask -X POST $A)" = 401 ] || no "the question without the token: $(cat $T/s.body)"
[ "$(ask -X POST -H "Authorization: Bearer $tok" $A)" = 200 ] && [ "$(node -pe 'const j = JSON.parse(require("fs").readFileSync(0)); `${j.app} ${j.accepted} ${typeof j.why}`' < $T/s.body)" = "1 false string" ] || no "the question: $(cat $T/s.body)"
[ "$(ask -X POST -H "Authorization: Bearer $tok" -d '{"app":480}' $A)" = 400 ] || no "an app in the request: $(cat $T/s.body)"
[ "$(ask -X POST -H "Authorization: Bearer $tok" $S/v1/apps/nothing/steam)" = 404 ] || no "an app that is not here: $(cat $T/s.body)"
[ "$(ask -X POST -H "Authorization: Bearer $tok" -H 'Origin: https://example.com' $A)" = 403 ] || no "another origin: $(cat $T/s.body)"
[ $bad = 0 ] && echo "steam: the local server asks with the token only, about the image's app only"

# the page
chrome=${CHROME:-}; [ -n "$chrome" ] || { [ "$(uname)" = Darwin ] && chrome="/Applications/Google Chrome.app/Contents/MacOS/Google Chrome" || chrome=$(command -v google-chrome || true); }
if [ -z "$chrome" ] || [ ! -x "$chrome" ]; then echo "steam: the page not run: no Chrome (CHROME=<its binary>)"; exit $bad; fi
export CHROME=$chrome TIMEOUT=60
unset SW_STRICT; page() { node tools/run-chrome.mjs "$@"; }
URL=$(cat $T/no.url) page > $T/page-no.txt 2>&1 & a=$!; URL=$(cat $T/yes.url) page > $T/page-yes.txt 2>&1 & b=$!; page $T/image > $T/page-image.txt 2>&1 & c=$!
wait $a $b $c
grep -q '^SteamAPI_Init: 1 ' $T/page-no.txt && grep -q 'Steam: app 1: no: ' $T/page-no.txt || no "pisco open's page: $(grep -i steam $T/page-no.txt | head -3)"
grep -q '^SteamAPI_Init: 0 ' $T/page-yes.txt && grep -q '^after: user 0' $T/page-yes.txt || no "pisco open's page with the stand-in: $(grep -i steam $T/page-yes.txt | head -3)"
grep -q '^SteamAPI_Init: 1 ' $T/page-image.txt && grep -q 'Steam: not asked' $T/page-image.txt || no "a page of an image's address: $(grep -i steam $T/page-image.txt | head -3)"
[ $bad = 0 ] && echo "steam: pisco open's page passes on the no and the stand-in's yes; a page of an image's address does not ask"
exit $bad
