#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/gfx/rottr.sh: Rise of the Tomb Raider (Windows x64, Direct3D 11 and 12; docs/rise-of-the-tomb-raider.md)
# from the person's installed game: its code lifted and built for wasm64 with its recipe's choices (RT1), and started
# in Node, strict, on the virtual clock, with the recipe's argument -nolauncher (RT2).
#   ROTTR_DIR  the installed game (default ~/games/rise-of-the-tomb-raider): ROTTR.exe and the DLLs beside it, read
#              in place and never changed
#   ROTTR_FRAMES  how many frames the run is given (default 900: 15 s of the game's time, about as many on an M1)
#   JOBS       compilers at once (default 4); the first build takes 2 minutes on an M1 (7 CPU-minutes) and 400 MB
# Passes when the six images the recipe lifts (the exe, Microsoft's C++ runtime's three DLLs, Bink 2 and GOG's
# stand-in for Steam's API; Galaxy's SDK and Tobii's client are the base's libraries) are lifted and compiled into
# app.wasm, and the start does what docs/rise-of-the-tomb-raider.md#progress says: Galaxy's sign-in fails as it
# does without a client, the game makes its Direct3D 11 device and its swap chain, and shows its frames: strict, so that
# the first function nothing answers ends the run and fails the test, and with every GPU record consistent. The game's folder is read in place, never written.
set -uo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd); cd "$root"
game=${ROTTR_DIR:-$HOME/games/rise-of-the-tomb-raider}; frames=${ROTTR_FRAMES:-900}; out=out/rottr; mkdir -p $out
sha() { if command -v sha256sum > /dev/null; then sha256sum "$1"; else shasum -a 256 "$1"; fi | cut -d' ' -f1; }
# the images lifted, as docs/rise-of-the-tomb-raider.md names them (GOG's build 1.0.1.2)
while read -r want name; do
  [ -f "$game/$name" ] || { echo "$name is not in $game"; exit 1; }
  [ "$(sha "$game/$name")" = "$want" ] || { echo "$name is not GOG's build 1.0.1.2 (its sha256 differs)"; exit 1; }
done <<'LIST'
6063900f2c41c5f7916eb44745a976467a86181f2a82f55a878f67d7a8814269 ROTTR.exe
762c1beb041e72149d605f4051695a9634c56e62a517c46d45ff97590f61403c msvcp140.dll
3242739842db5f32021de2ba87b4e5c884fcf47cb97b65fe38a4f8ad28722d98 vcruntime140.dll
721831b56cbc8531802b036044610f7442397d02a58ebe82aa82fc7f9d99b2d8 vcruntime140_1.dll
c39ee45466625a5ff0fb26a52ba9e24f74fb862de8ae93c982d6ee259720115f bink2w64.dll
aac1218343070a3478745f0e13805df849c390ce94eb980af2e4514b26a74fdc steam_api64.dll
LIST

# ---- built from the folder with the recipe's choices (its [hints.pisco] are given here: tools/build-app.sh reads the rest) ----
start=$(date +%s)
RECIPE=recipes/rise-of-the-tomb-raider/recipe.toml WIDTH=wasm64 SPLIT=32 JOBS=${JOBS:-4} OPT="-O2 -mllvm -enable-gvn-memdep=false" \
  tools/build-app.sh "$game/ROTTR.exe" $out/wasm > $out/build.log 2>&1 || { echo "the build failed ($out/build.log):"; tail -3 $out/build.log | cut -c1-300; exit 1; }
lifted=$(grep -o 'lifted [0-9]* functions .*' $out/build.log | head -1)
case $lifted in *' in 6 images, '*) ;; *) echo "the lift is not the six images the recipe names: $lifted"; exit 1 ;; esac
echo "built in $(( $(date +%s) - start )) s: $(echo "$lifted" | sed 's/ (.*) in / in /'), $(grep -o '[0-9]* instructions ([0-9.]* %)' $out/build.log | head -1) not lifted, app.wasm $(( $(wc -c < $out/wasm/app.wasm) / 1000000 )) MB (wasm64)"

# ---- the start ----
start=$(date +%s)
SW_STRICT=1 SW_TRACE=1 SW_CLOCK=16667 SW_EXIT_FRAMES=$frames timeout 1800 node web/run-node.mjs $out/wasm/app.wasm "$game/ROTTR.exe" -nolauncher > $out/start.log 2>&1; code=$?
need() { grep -q "$1" $out/start.log || { echo "the start did not get to: $2"; grep -v '^pisco:   \|CreateFile .*error [23]$\|GetProcAddress: ' $out/start.log | tail -4 | cut -c1-300; exit 1; }; }
need 'galaxy64: Init' "Galaxy's Init"
need 'galaxy64: OnAuthFailure(GALAXY_SERVICE_NOT_AVAILABLE)' "the sign-in's failure"
need 'tobii: initialised' "Tobii's client"
need 'dxgi: swap chain 1920x1080 format 29, 1 buffers, for Direct3D 11' "the Direct3D 11 device and its swap chain"
# strict: a function nothing answers, code not lifted or a trap ends the run before its frames are through
stop=$(grep 'import not implemented: \|indirect call or jump\|is not lifted yet' $out/start.log | head -1)
shown=$(sed -n 's/.* \([0-9]*\) presents; .*/\1/p' $out/start.log | tail -1); bad=$(sed -n 's/.* presents; \([0-9]*\) of the records were inconsistent.*/\1/p' $out/start.log | tail -1)
[ $code = 0 ] || { echo "stopped after ${shown:-no} of $frames frames (exit code $code): $stop"; grep -v '^pisco:   \|CreateFile .*error [23]$\|GetProcAddress: ' $out/start.log | tail -4 | cut -c1-300; exit 1; }
[ "$bad" = 0 ] || { echo "${bad:-no count} of the GPU records were inconsistent ($out/start.log)"; exit 1; }
echo "ran in $(( $(date +%s) - start )) s, strict: Galaxy says nobody is signed in, Tobii finds no tracker, Direct3D 11 with a 1920x1080 swap chain, $shown frames, no GPU record inconsistent"
