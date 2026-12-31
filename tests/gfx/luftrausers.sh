#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/gfx/luftrausers.sh [can]: LUFTRAUSERS (Windows x86, OpenGL 2.1; docs/luftrausers.md) from the person's installed
# game: the recipe's own steps (its digest of the game's files, Microsoft's runtime out of its setup program), its code
# lifted and built with the recipe's choices, and the recipe's session played in Node, strict, on the virtual clock: the
# notices of a first start, the opening scene, the title, and a flight that lasts until it has hit an enemy.
#   LUFTRAUSERS_DIR  the installed game (default ~/games/Luftrausers): bin/ and data/, read in place and never changed
#   VC2010           Microsoft's vcredist_x86.exe of 2010 (default ~/Downloads/vcredist_x86.exe; the recipe names its
#                    address and digest)
#   JOBS             compilers at once (default 4); the first build took 6 to 13 minutes on 4 cores, 22 beside other work
# `can`: why it cannot run (no game, no setup program of 2010), else nothing.
# Passes when the seven images the recipe lifts are lifted and compiled, and the session gets to its end: strict, so
# that the first function nothing answers and the first thing OpenGL is unsure of end the run and fail the test, with
# every GPU record consistent, Steam's library finding no Steam, and the keys having done what they are for: the title
# draws with more pipelines than the notices; the player's save is there, which the game writes after the opening scene;
# and the game's own log has the letters of its combo counter, which it loads when the plane first hits something, by a
# shot or by running into it (each of 27 flights that fired on had them, none of 4 runs of the same length whose plane
# stayed on its ship). How much is drawn differs from run to run (clouds and enemies are placed at random).
# The run is not from an image: Microsoft's two DLLs lie beside the exe, and the host starts the game in its folder.
set -uo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd); cd "$root"
game=${LUFTRAUSERS_DIR:-$HOME/games/Luftrausers}; setup=${VC2010:-$HOME/Downloads/vcredist_x86.exe}
sha() { if command -v sha256sum > /dev/null; then sha256sum "$1"; else shasum -a 256 "$1"; fi | cut -d' ' -f1; }
why() {
  [ -f "$game/bin/Luftrausers.exe" ] || { echo "no installed game at LUFTRAUSERS_DIR=$game"; return; }
  [ -f "$setup" ] || { echo "no vcredist_x86.exe at VC2010=$setup"; return; }
  [ "$(sha "$setup")" = 99dce3c841cc6028560830f7866c9ce2928c98cf3256892ef8e6cf755147b0d8 ] || echo "VC2010=$setup is not that of 2010 (10.0.40219.325)"
}
w=$(why)
if [ "${1:-}" = can ]; then [ -z "$w" ] || { echo "$w"; exit 1; }; exit 0; fi
[ -z "$w" ] || { echo "$w"; exit 1; }
game=$(cd "$game" && pwd); setup=$(cd "$(dirname "$setup")" && pwd)/$(basename "$setup")
out=out/luftrausers-test; app=$out/app; mkdir -p $app/bin $app/data

target/release/pisco build recipes/luftrausers --files-only --input "game=$game" --input "vc2010=$setup" > $out/files.log 2>&1 ||
  { echo "the recipe's steps failed ($out/files.log):"; tail -3 $out/files.log | cut -c1-300; exit 1; }
grep -q 'luftrausers: its files, 130, ' $out/files.log || { echo "the recipe's steps did not place 130 files ($out/files.log)"; exit 1; }
for f in Luftrausers.exe SDL2.dll libsndfile-1.dll openal32.dll steam_api.dll; do cp -f "$game/bin/$f" $app/bin/ || exit 1; done
for d in CREDITS bgm gfx licenses res sfx; do ln -sfn "$game/data/$d" $app/data/$d || exit 1; done
PISCO_BURN_PC=windows-x86 PISCO_BURN=$setup PISCO_BURN_FILES=msvcr100.dll,msvcp100.dll PISCO_BURN_OUT=$root/$app/bin \
  cargo test --release -p pisco --bin pisco -- --ignored --exact installers::burn_tests::burn_bundle > $out/vc2010.log 2>&1 ||
  { echo "msvcr100.dll and msvcp100.dll did not come out of $setup ($out/vc2010.log)"; exit 1; }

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
for shot in notice scene title flight fire hit; do grep -q "checkpoint $shot frame" $out/start.log || { echo "the session did not get to: $shot"; exit 1; }; done
grep -q 'unable to locate a running instance of Steam' $out/start.log || { echo "Steam's library did not say that Steam is not running"; exit 1; }
bad=$(sed -n 's/.* presents; \([0-9]*\) of the records were inconsistent.*/\1/p' $out/start.log | tail -1)
[ "$bad" = 0 ] || { echo "${bad:-no count} of the GPU records were inconsistent ($out/start.log)"; exit 1; }
draws=$(sed -n 's/.*checkpoint hit frame [0-9]*: \([0-9]*\) draws.*/\1/p' $out/start.log)
# (3 pipelines while the notices are shown, and to the end if no key gets to the game)
pipes() { sed -n "s/.*checkpoint $1 frame [0-9]*: .*draws, \([0-9]*\) pipelines.*/\1/p" $out/start.log; }
n=$(pipes title); [ "${n:-0}" -ge 8 ] || { echo "at the title ${n:-no} pipelines, not 8 or more: the keys did not get the game there ($out/start.log)"; exit 1; }
[ -n "$draws" ] || { echo "no count of draws ($out/start.log)"; exit 1; }
[ -n "$(find $out/saves -ipath '*/.luftrausers/save.*' -type f -size +0 2> /dev/null)" ] || { echo "the player's save was not written ($out/saves)"; exit 1; }
log=$(find $out/saves -iname dex_log.txt -type f 2> /dev/null | head -1)
grep -qs 'gfx/shaders/combofont.shader' "$log" || { echo "no combo in the game's log: the plane did not take off, or hit nothing (${log:-no log in $out/saves})"; exit 1; }
echo "played in $(( $(date +%s) - start )) s, strict: the notices, the opening scene, the title and a flight that hit an enemy; no Steam found, $draws draws, the save written, no GPU record inconsistent"
