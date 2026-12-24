#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/gfx/sottr.sh: Shadow of the Tomb Raider (Windows x64, Direct3D 11 and 12; docs/shadow-of-the-tomb-raider.md)
# from the person's installed game: its code lifted and built for wasm64 with its recipe's choices, and started in Node,
# strict, on the virtual clock, with the recipe's arguments.
#   SOTTR_DIR  the installed game (default ~/games/shadow-of-the-tomb-raider): SOTTR.exe and the DLLs beside it, read
#              in place and never changed
#   SOTTR_FRAMES  how many frames the run is given (default 900: 15 s of the game's time)
#   JOBS       compilers at once (default 4); the first build takes about 3 minutes on an M1
# Passes when the eight images the recipe lifts (the exe, Microsoft's C++ runtime's three DLLs, Bink 2, AMD's AGS, NVIDIA's
# Ansel and GOG's stand-in for Steam's API) are lifted and compiled into app.wasm, and the start does what
# docs/shadow-of-the-tomb-raider.md#the-start-in-node says: Galaxy's sign-in fails as it does without a client, there is no
# eye tracker, no XeSS and no GeForce Experience, the game makes its Direct3D 11 device and its swap chain, and shows its
# frames: strict, so that the first function nothing answers ends the run and fails the test, and with every GPU record
# consistent.
set -uo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd); cd "$root"
game=${SOTTR_DIR:-$HOME/games/shadow-of-the-tomb-raider}; frames=${SOTTR_FRAMES:-900}; out=out/sottr; mkdir -p $out
# the images lifted, by their sizes in GOG's build 1.0.1.1 (docs/shadow-of-the-tomb-raider.md)
while read -r want name; do
  [ -f "$game/$name" ] || { echo "$name is not in $game"; exit 1; }
  [ "$(wc -c < "$game/$name" | tr -d ' ')" = "$want" ] || { echo "$name is not GOG's build 1.0.1.1 (its size differs)"; exit 1; }
done <<'LIST'
39940096 SOTTR.exe
564088 msvcp140.dll
96144 vcruntime140.dll
36728 vcruntime140_1.dll
380416 bink2w64.dll
111616 amd_ags_x64.dll
667664 AnselSDK64.dll
2673152 steam_api64.dll
LIST

# ---- built from the folder with the recipe's choices (its [code] and [hints.pisco] are given here: tools/build-app.sh reads the rest) ----
start=$(date +%s)
RECIPE=recipes/shadow-of-the-tomb-raider/recipe.toml WIDTH=wasm64 SPLIT=32 JOBS=${JOBS:-4} OPT="-O2 -mllvm -enable-gvn-memdep=false" \
  LOAD="$game/AnselSDK64.dll=AnselSDK64.dll" tools/build-app.sh "$game/SOTTR.exe" $out/wasm > $out/build.log 2>&1 || { echo "the build failed ($out/build.log):"; tail -3 $out/build.log | cut -c1-300; exit 1; }
lifted=$(grep -o 'lifted [0-9]* functions .*' $out/build.log | head -1)
case $lifted in *' in 8 images, '*) ;; *) echo "the lift is not the eight images the recipe names: $lifted"; exit 1 ;; esac
echo "built in $(( $(date +%s) - start )) s: $(echo "$lifted" | sed 's/ (.*) in / in /'), $(grep -o '[0-9]* instructions ([0-9.]* %)' $out/build.log | head -1) not lifted, app.wasm $(( $(wc -c < $out/wasm/app.wasm) / 1000000 )) MB (wasm64)"

# ---- the start ----
start=$(date +%s)
SW_STRICT=1 SW_TRACE=1 SW_CLOCK=16667 SW_EXIT_FRAMES=$frames timeout 1800 node web/run-node.mjs $out/wasm/app.wasm "$game/SOTTR.exe" -nolauncher -noepic -nodriverwarning > $out/start.log 2>&1; code=$?
need() { grep -q "$1" $out/start.log || { echo "the start did not get to: $2"; grep -v '^pisco:   \|CreateFile .*error [23]$\|GetProcAddress: ' $out/start.log | tail -4 | cut -c1-300; exit 1; }; }
need 'tobii: no eye tracker here' "Tobii's client"
need 'galaxy64: Init' "Galaxy's Init"
need 'galaxy64: OnAuthFailure(GALAXY_SERVICE_NOT_AVAILABLE)' "the sign-in's failure"
need 'xess: this device is not supported' "XeSS"
need 'dxgi: swap chain 1920x1080 format 28, 1 buffers, for Direct3D 11' "the Direct3D 11 device and its swap chain"
need 'gfesdk: no GeForce Experience here' "GeForce Experience's SDK"
# strict: a function nothing answers, code not lifted or a trap ends the run before its frames are through
stop=$(grep 'import not implemented: \|indirect call or jump\|is not lifted yet' $out/start.log | head -1)
shown=$(sed -n 's/.* \([0-9]*\) presents; .*/\1/p' $out/start.log | tail -1); bad=$(sed -n 's/.* presents; \([0-9]*\) of the records were inconsistent.*/\1/p' $out/start.log | tail -1)
[ $code = 0 ] || { echo "stopped after ${shown:-no} of $frames frames (exit code $code): $stop"; grep -v '^pisco:   \|CreateFile .*error [23]$\|GetProcAddress: ' $out/start.log | tail -4 | cut -c1-300; exit 1; }
[ "$bad" = 0 ] || { echo "${bad:-no count} of the GPU records were inconsistent ($out/start.log)"; exit 1; }
echo "ran in $(( $(date +%s) - start )) s, strict: Galaxy says nobody is signed in, no eye tracker, no XeSS, no GeForce Experience, Direct3D 11 with a 1920x1080 swap chain, $shown frames, no GPU record inconsistent"
