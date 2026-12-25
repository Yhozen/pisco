#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/gfx/luftrausers.sh: LUFTRAUSERS (Windows x86, OpenGL 2.1; docs/luftrausers.md) from the person's installed game:
# its code lifted and built with its recipe's choices, and the recipe's session played in Node, strict, on the virtual
# clock: the notices of a first start, the opening scene, the title, and a flight with a few shots fired.
#   LUFTRAUSERS_DIR  the installed game (default ~/games/Luftrausers): bin/ and data/, read in place and never changed
#   VC2010           Microsoft's vcredist_x86.exe of 2010 (default ~/Downloads/vcredist_x86.exe; the recipe names its
#                    address and digest)
#   CABEXTRACT       cabextract (default: the one on PATH, else ~/tools/cabextract/bin/cabextract)
#   JOBS             compilers at once (default 4); the first build takes 6 minutes on 4 cores
# Passes when the seven images the recipe lifts are lifted and compiled, and the session gets to its end: strict, so
# that the first function nothing answers and the first thing OpenGL is unsure of end the run and fail the test, with
# every GPU record consistent, Steam's library finding no Steam, and the player's save written.
set -uo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd); cd "$root"
game=${LUFTRAUSERS_DIR:-$HOME/games/Luftrausers}; out=out/luftrausers-test; mkdir -p $out
VC2010=$(realpath -m "${VC2010:-$HOME/Downloads/vcredist_x86.exe}")
cab=${CABEXTRACT:-$(command -v cabextract || echo "$HOME/tools/cabextract/bin/cabextract")}
sha() { if command -v sha256sum > /dev/null; then sha256sum "$1"; else shasum -a 256 "$1"; fi | cut -d' ' -f1; }
# the images lifted, as Steam ships them
while read -r want name; do
  [ -f "$game/bin/$name" ] || { echo "$name is not in $game/bin"; exit 1; }
  [ "$(sha "$game/bin/$name")" = "$want" ] || { echo "$name is not the one the recipe is for (its sha256 differs)"; exit 1; }
done <<'LIST'
6dce1767f158e04cea2f3e86d3d2ab2e3801fc4b4894df38ad099d8d43a91298 Luftrausers.exe
10cf5b6b7823da1d8bb4811d728407110f26bbd60095e2ff8e2821e6120881fa SDL2.dll
d5885a6c8579de0f013f7b2a1fd173acee3d38fcab8c1fb74e8fe11684fbf714 libsndfile-1.dll
c3ea94f043657b700cc7d59dd8695d6818c9b83dc514755d261864e17203d89a openal32.dll
6756b377865f55e1c8c8a21526f87559741f204036ce33e5be594d3e13b53bce steam_api.dll
LIST

# the game's files with Microsoft's C++ runtime beside the exe, in a folder of the test's own
app=$out/app; mkdir -p $app/bin $app/data $out/vc
for f in Luftrausers.exe SDL2.dll libsndfile-1.dll openal32.dll steam_api.dll; do cp -f "$game/bin/$f" $app/bin/; done
for d in CREDITS bgm gfx licenses res sfx; do ln -sfn "$(cd "$game" && pwd)/data/$d" $app/data/$d; done
if [ ! -f $app/bin/msvcr100.dll ] || [ ! -f $app/bin/msvcp100.dll ]; then
  [ -x "$cab" ] || { echo "no cabextract (CABEXTRACT)"; exit 1; }
  [ "$(sha "$VC2010" 2> /dev/null)" = 99dce3c841cc6028560830f7866c9ce2928c98cf3256892ef8e6cf755147b0d8 ] || { echo "$VC2010 is not the redistributable the recipe names"; exit 1; }
  (cd $out/vc && "$cab" -q "$VC2010" && "$cab" -q -F 'F_CENTRAL_msvc?100_x86' vc_red.cab) > /dev/null 2>&1 || { echo "msvcr100.dll and msvcp100.dll are not in $VC2010"; exit 1; }
  for n in r p; do cp $out/vc/F_CENTRAL_msvc${n}100_x86 $app/bin/msvc${n}100.dll || exit 1; done
fi

start=$(date +%s)
RECIPE=recipes/luftrausers/recipe.toml JOBS=${JOBS:-4} tools/build-app.sh $app/bin/Luftrausers.exe $out/wasm > $out/build.log 2>&1 ||
  { echo "the build failed ($out/build.log):"; tail -3 $out/build.log | cut -c1-300; exit 1; }
lifted=$(grep -o 'lifted [0-9]* functions' $out/build.log | head -1)
grep -q '32-bit app: 7 images, ' $out/build.log || { echo "the lift is not the seven images the recipe names"; exit 1; }
echo "built in $(( $(date +%s) - start )) s: $lifted, app.wasm $(( $(wc -c < $out/wasm/app.wasm) / 1000000 )) MB"

start=$(date +%s); rm -rf $out/saves
SW_ROOT=$app SW_STRICT=1 SW_CLOCK=16667 SW_SAVES=$out/saves SW_SESSION=recipes/luftrausers/sessions/start.json timeout 300 \
  node web/run-node.mjs $out/wasm/app.wasm $app/bin/Luftrausers.exe > $out/start.log 2>&1; code=$?
[ $code = 0 ] || { echo "the session stopped (exit code $code):"; grep -v '^pisco:   ' $out/start.log | tail -4 | cut -c1-300; exit 1; }
for shot in notice scene title flight fire; do grep -q "checkpoint $shot frame" $out/start.log || { echo "the session did not get to: $shot"; exit 1; }; done
grep -q 'unable to locate a running instance of Steam' $out/start.log || { echo "Steam's library did not say that Steam is not running"; exit 1; }
bad=$(sed -n 's/.* presents; \([0-9]*\) of the records were inconsistent.*/\1/p' $out/start.log | tail -1)
[ "$bad" = 0 ] || { echo "${bad:-no count} of the GPU records were inconsistent ($out/start.log)"; exit 1; }
draws=$(sed -n 's/.*checkpoint fire frame [0-9]*: \([0-9]*\) draws.*/\1/p' $out/start.log)
[ -n "$(find $out/saves -ipath '*.luftrausers*' -type f 2> /dev/null)" ] || { echo "the player's save was not written ($out/saves)"; exit 1; }
echo "played in $(( $(date +%s) - start )) s, strict: the notices, the opening scene, the title and a flight; no Steam found, ${draws:-no} draws, the save written, no GPU record inconsistent"
