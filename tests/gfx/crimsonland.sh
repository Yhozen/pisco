#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/gfx/crimsonland.sh: Crimsonland (Windows x64, Direct3D 11; docs/crimsonland.md) from the person's installed
# game: its code lifted and built with its recipe's choices, and the recipe's session played in Node, strict, on the
# host's clock: the title screen, the menu, the chapters, the quests, and the first quest with a few shots fired.
#   CRIMSONLAND_DIR  the installed game (default ~/games/crimsonland): Crimsonland.exe and the DLLs beside it, read in
#                    place and never changed
#   JOBS             compilers at once (default 4); the first build takes 3 minutes on 4 cores
# Passes when the four images the recipe lifts are lifted and compiled, and the session gets to its end: strict, so that
# the first function nothing answers ends the run and fails the test, with every GPU record consistent, Steam's library
# finding no Steam, the player's profile saved, and the pipelines few: the game makes its depth state again in every
# frame, and each was once a pipeline of its own (3,996 after 2,000 frames).
# Not on the virtual clock: a thread of the game's loads its pictures while the title is shown, and frames that take no
# time outrun it: the session's clicks then come before the menu is there.
set -uo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd); cd "$root"
game=${CRIMSONLAND_DIR:-$HOME/games/crimsonland}; out=out/crimsonland-test; mkdir -p $out
sha() { if command -v sha256sum > /dev/null; then sha256sum "$1"; else shasum -a 256 "$1"; fi | cut -d' ' -f1; }
# the images lifted, as Steam ships them (version 1.3.5.2)
while read -r want name; do
  [ -f "$game/$name" ] || { echo "$name is not in $game"; exit 1; }
  [ "$(sha "$game/$name")" = "$want" ] || { echo "$name is not Steam's version 1.3.5.2 (its sha256 differs)"; exit 1; }
done <<'LIST'
9a69a83ee6f4f41fbdb5b3abacd7f2d8d12dcf074fedf9cc639c5f17584aeef4 Crimsonland.exe
440ab24668ac5992f2aa9ebcc244a1d9c3415c97c1bf391738e2c261bded3154 prog.dll
d3a3aefa76836b69deb6ad3c4b94952e104dd17b4885e8962c2619b807270a62 module-steam.dll
0f16cef53bba8ce21056ecb49aa254eb407759a7ab1095452730695d7d8199a4 steam_api64.dll
LIST

start=$(date +%s)
RECIPE=recipes/crimsonland/recipe.toml JOBS=${JOBS:-4} LOAD="$game/prog.dll=prog.dll $game/module-steam.dll=module-steam.dll" \
  tools/build-app.sh "$game/Crimsonland.exe" $out/wasm > $out/build.log 2>&1 || { echo "the build failed ($out/build.log):"; tail -3 $out/build.log | cut -c1-300; exit 1; }
lifted=$(grep -o 'lifted [0-9]* functions .*' $out/build.log | head -1)
case $lifted in *' in 4 images, '*) ;; *) echo "the lift is not the four images the recipe names: $lifted"; exit 1 ;; esac
echo "built in $(( $(date +%s) - start )) s: $(echo "$lifted" | sed 's/ (.*) in / in /'), app.wasm $(( $(wc -c < $out/wasm/app.wasm) / 1000000 )) MB"

start=$(date +%s); rm -rf $out/saves
SW_STRICT=1 SW_SAVES=$out/saves SW_SESSION=recipes/crimsonland/sessions/start.json timeout 600 node web/run-node.mjs $out/wasm/app.wasm "$game/Crimsonland.exe" > $out/start.log 2>&1; code=$?
said() { grep -v '^pisco:   ' $out/start.log | tail -4 | cut -c1-300; }
stop=$(grep 'import not implemented: \|indirect call or jump\|is not lifted yet' $out/start.log | head -1)
[ $code = 0 ] || { echo "the session stopped (exit code $code): $stop"; said; exit 1; }
for shot in title menu chapters quests quest; do grep -q "checkpoint $shot frame" $out/start.log || { echo "the session did not get to: $shot"; said; exit 1; }; done
grep -q 'did not locate a running instance of Steam' $out/start.log || { echo "Steam's library did not say that Steam is not running"; exit 1; }
bad=$(sed -n 's/.* presents; \([0-9]*\) of the records were inconsistent.*/\1/p' $out/start.log | tail -1)
[ "$bad" = 0 ] || { echo "${bad:-no count} of the GPU records were inconsistent ($out/start.log)"; exit 1; }
pipes=$(sed -n 's/.*null back end): \([0-9]*\) different pipelines drawn with.*/\1/p' $out/start.log | tail -1)
[ "${pipes:-1000}" -le 10 ] || { echo "${pipes:-no count of} different pipelines drawn with: the game has 3 ($out/start.log)"; exit 1; }
[ -n "$(find $out/saves -path '*profiles*' -name '1.xml' 2> /dev/null)" ] || { echo "the player's profile was not saved ($out/saves)"; exit 1; }
echo "played in $(( $(date +%s) - start )) s, strict: the title, the menu, the chapters, the quests and the first quest; no Steam found, $pipes pipelines, the profile saved, no GPU record inconsistent"
