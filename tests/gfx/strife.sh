#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/gfx/strife.sh: Strife (Windows x86, Direct3D 11; docs/strife.md) from the person's installed game: its image built by
# `pisco build recipes/strife`, and the practice match the image starts run in Node, strict, on the host's clock, until the
# player is in it.
#   STRIFE_DIR  the installed game (default ~/games/strife): bin/, base/ and game/, read in place and never changed
#   REDIST_X86  a folder with Microsoft's msvcp120.dll, msvcr120.dll and d3dx10_43.dll, 32-bit (default ~/games/redist-x86)
#   JOBS        compilers at once; each takes up to 1.7 GB of memory. The first build takes half an hour with two
#   STRIFE_TIME how many seconds the match may take to start (default 900; 6 minutes on two cores)
# Passes when the game's own log says that its server and its client are there, that nine bots joined and that the
# player is in the match ("New: 7-game"), it still runs half a minute later, and nothing the game called was missing: strict, so that
# the first function nothing answers ends the run. The game does not end by itself: the test ends it.
set -uo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd); cd "$root"
game=${STRIFE_DIR:-$HOME/games/strife}; redist=${REDIST_X86:-$HOME/games/redist-x86}; out=out/strife-test; mkdir -p $out
sha() { if command -v sha256sum > /dev/null; then sha256sum "$1"; else shasum -a 256 "$1"; fi | cut -d' ' -f1; }
# the programs the lift starts from, as Steam ships them (version 1.1.3.0)
while read -r want name; do
  [ -f "$game/$name" ] || { echo "$name is not in $game"; exit 1; }
  [ "$(sha "$game/$name")" = "$want" ] || { echo "$name is not Steam's version 1.1.3.0 (its sha256 differs)"; exit 1; }
done <<'LIST'
271db51ace6c6d1b8f8872fa08df38429801d8b6a643f0cf9ca9cfca7da8a4f3 bin/strife.exe
3c6b6ea2e6af8f54e3d6198c7eb8441664c23d0c2f36bc3c43f0edf5181aeb9b bin/k2.dll
LIST
for f in msvcp120.dll msvcr120.dll d3dx10_43.dll; do [ -f "$redist/$f" ] || { echo "$f is not in $redist"; exit 1; }; done

start=$(date +%s); img=$out/image
target/release/pisco build recipes/strife --yes --input game="$game" --input redist="$redist" --out $img > $out/build.log 2>&1 || { echo "the build failed ($out/build.log):"; tail -3 $out/build.log | cut -c1-300; exit 1; }
echo "image built in $(( $(date +%s) - start )) s"

start=$(date +%s); log=$out/start.log; rm -rf $out/saves
SW_STRICT=1 SW_SAVES=$out/saves node web/run-node.mjs $img > $log 2>&1 & pid=$!
trap 'kill $pid 2> /dev/null' EXIT
in=0
while kill -0 $pid 2> /dev/null && [ $(( $(date +%s) - start )) -lt "${STRIFE_TIME:-900}" ]; do
  if grep -q 'New: 7-game' $log; then in=$(( $(date +%s) - start )); sleep 30; break; fi
  sleep 2
done
alive=1; kill -0 $pid 2> /dev/null || alive=0
stop=$(grep 'import not implemented: \|indirect call or jump\|is not lifted yet\|Error: \(offset\|memory\)' $log | head -1)
[ $alive = 1 ] || { wait $pid; echo "the game ended (exit code $?): $stop"; tail -4 $log | cut -c1-300; exit 1; }
[ $in != 0 ] || { echo "the player was not in the match after ${STRIFE_TIME:-900} s ($log)"; exit 1; }
for said in 'Started server "Strife - Game Server"' 'Started client "Strife - Game Client"' 'Received first server frame' 'NETCMD_CLIENT_IN_GAME'; do grep -q "$said" $log || { echo "the game's log does not say: $said ($log)"; exit 1; }; done
bots=$(grep -c 'Sv: Bot chose ' $log); [ "$bots" -ge 9 ] || { echo "$bots bots chose a hero, not nine ($log)"; exit 1; }
echo "in the match after $in s, strict, and half a minute more: its server and client in one process, $bots bots, nothing missing"
