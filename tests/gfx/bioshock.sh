#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/gfx/bioshock.sh: BioShock Remastered (Windows x86, Direct3D 11; docs/bioshock.md) from the user's installed
# game, built from a folder and started in Node, strict, on the virtual clock. Until `pisco build` reads the
# installer, the folder is put together here from links: the game's Build\Final and ContentBaked, and Microsoft's
# DLLs the game needs in WINDOWS\system32, taken out of the redistributables the installer leaves beside the game
# (cabextract) and checked by their sha256.
#   BIOSHOCK_DIR     the installed game (default ~/games/bioshock-remastered): Build/Final/BioshockHD.exe, ContentBaked/
#   BIOSHOCK_REDIST  its redistributables (default $BIOSHOCK_DIR/__redist): DirectX/, MSVC2012/, MSVC2017/
#   CABEXTRACT       cabextract (default: the one on PATH, else ~/tools/cabextract/bin/cabextract)
#   JOBS             compilers at once (default 4); the build takes 15 CPU-minutes and 500 MB the first time
# Passes when the start gets as far as docs/bioshock.md#progress says: Galaxy's sign-in fails as it does without a
# client, the game makes its window, its Direct3D 11 device and its swap chain, and the run stops where it stops
# today (the last check below, which moves on with the game).
set -uo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd); cd "$root"
game=${BIOSHOCK_DIR:-$HOME/games/bioshock-remastered}; redist=${BIOSHOCK_REDIST:-$game/__redist}; out=out/bioshock; stage=$root/$out/stage
cab=${CABEXTRACT:-$(command -v cabextract || echo "$HOME/tools/cabextract/bin/cabextract")}
MINGW=${MINGW:-$HOME/tools/llvm-mingw-20261117-ucrt-ubuntu-22.04-x86_64}; export MINGW
[ -x "$cab" ] || { echo "no cabextract (CABEXTRACT)"; exit 1; }
sha() { if command -v sha256sum > /dev/null; then sha256sum "$1"; else shasum -a 256 "$1"; fi | cut -d' ' -f1; }
[ "$(sha "$game/Build/Final/BioshockHD.exe")" = f508a3d568be683b3a3af68b59c4dce4f161362ea10ad6701f132f9706c69d2a ] || { echo "BioshockHD.exe is not GOG's 1.0.122872 (its sha256 differs)"; exit 1; }

# ---- the folder the module runs from: C:\title is Build\Final, ..\..\ContentBaked beside it, C:\WINDOWS\system32 ----
sys=$stage/WINDOWS/system32; tmp=$out/redist
if [ ! -f "$stage/.done" ]; then
  rm -rf "$stage" "$tmp"; mkdir -p "$sys" "$tmp"
  for f in "$game"/Build/Final/*; do ln -s "$f" "$stage/"; done
  ln -s "$game/ContentBaked" "$stage/ContentBaked"
  "$cab" -q -F D3DCompiler_43.dll -d "$sys" "$redist/DirectX/Jun2010_D3DCompiler_43_x86.cab" 2> /dev/null   # (it warns of the cabinet's signature; the sha256 below is the check)
  # a Visual C++ redistributable is a WiX Burn bundle: cabinets (a0, a1...) inside one cabinet at the exe's end
  for v in 2012 2017; do "$cab" -q -d "$tmp/$v" "$redist/MSVC$v/vcredist_x86.exe" > /dev/null 2>&1; done
  for c in "$tmp"/2012/a*; do "$cab" -q -F 'F_CENTRAL_msvc?110_x86' -d "$tmp/2012x" "$c" > /dev/null 2>&1; done
  for c in "$tmp"/2017/a*; do "$cab" -q -F vcruntime140.dll -d "$sys" "$c" > /dev/null 2>&1; "$cab" -q -F msvcp140.dll -d "$sys" "$c" > /dev/null 2>&1; done
  cp "$tmp/2012x/F_CENTRAL_msvcr110_x86" "$sys/msvcr110.dll" && cp "$tmp/2012x/F_CENTRAL_msvcp110_x86" "$sys/msvcp110.dll" || { echo "the Visual C++ 2012 redistributable did not give msvcr110.dll and msvcp110.dll"; exit 1; }
  rm -rf "$tmp"
  while read -r want name; do
    [ -f "$sys/$name" ] || { echo "$name was not found in the redistributables at $redist"; exit 1; }
    [ "$(sha "$sys/$name")" = "$want" ] || { echo "$name is not the file docs/bioshock.md names (its sha256 differs)"; exit 1; }
  done <<'LIST'
2f23182ec6f4889397ac4bf03d62536136c5bdba825c7d2c4ef08c827f3a8a1c D3DCompiler_43.dll
b30160e759115e24425b9bcdf606ef6ebce4657487525ede7f1ac40b90ff7e49 msvcr110.dll
c8d5572ca8d7624871188f0acabc3ae60d4c5a4f6782d952b9038de3bc28b39a msvcp110.dll
f7ab3e530de4233c09ba669875d9d8f577582d01cb2c6b24f04a2309c88573c4 vcruntime140.dll
742605a79dc9eddbdca5224d3e26c321eab5f48290dbefdb6f11ebdadcf717b6 msvcp140.dll
LIST
  touch "$stage/.done"
fi

# ---- built from the folder with the recipe's choices (its [hints.pisco] are given here: tools/build-app.sh reads the rest) ----
start=$(date +%s)
RECIPE=recipes/bioshock-remastered/recipe.toml SPLIT=32 JOBS=${JOBS:-4} OPT="-O2 -mllvm -enable-gvn-memdep=false" DLL_DIR=$sys \
  tools/build-app.sh "$stage/BioshockHD.exe" $out/wasm > $out/build.log 2>&1 || { echo "the build failed ($out/build.log):"; tail -3 $out/build.log | cut -c1-300; exit 1; }
echo "built in $(( $(date +%s) - start )) s: $(grep -o '[0-9]* images.*' $out/build.log | head -1), app.wasm $(( $(wc -c < $out/wasm/app.wasm) / 1000000 )) MB"

# ---- the start ----
start=$(date +%s)
SW_STRICT=1 SW_TRACE=1 SW_CLOCK=16667 timeout 1800 node web/run-node.mjs $out/wasm/app.wasm "$stage/BioshockHD.exe" -nointro > $out/start.log 2>&1; code=$?
need() { grep -q "$1" $out/start.log || { echo "the start did not get to: $2"; grep -v '^pisco:   \|CreateFile .*error [23]$\|GetProcAddress: ' $out/start.log | tail -4 | cut -c1-300; exit 1; }; }
need 'galaxy: Init' "Galaxy's Init"
need 'galaxy: OnAuthFailure(GALAXY_SERVICE_NOT_AVAILABLE)' "the sign-in's failure"
need 'thread [0-9]* is named "Main Game Thread"' "the engine's main thread"
need 'class BioshockUnrealWLog ' "the log window"
need 'Direct3DCreate9' "the display adapter's query (Direct3D 9)"
need 'class BioshockUnrealWWindowsViewportWindow ' "the game's window"
need 'dxgi: swap chain [0-9x]* format 28, 1 buffers, for Direct3D 11' "the Direct3D 11 device and its swap chain"
# where it stops today: the game makes 50,176 small dynamic constant buffers, and the runtime keeps up to 1 MiB of
# the module's memory for each, so its 4 GiB are full after 3,715 of them (docs/bioshock.md#progress)
stop=$(grep 'import not implemented: \|indirect call or jump\|HeapAlloc: .* refused\|is not lifted yet' $out/start.log | head -1)
case $stop in
  *'HeapAlloc: '*' refused, with 4096 MiB of memory'*) ;;
  *) echo "the start stopped somewhere else (exit code $code): $stop"; grep -v '^pisco:   \|CreateFile .*error [23]$\|GetProcAddress: \|d3d11: buffer ' $out/start.log | tail -4 | cut -c1-300; exit 1 ;;
esac
echo "started in $(( $(date +%s) - start )) s, strict: Galaxy says nobody is signed in, the log and game windows are made, the Direct3D 11 device and its swap chain too, and it stops with the memory full after $(grep -c 'd3d11: buffer ' $out/start.log) of the game's constant buffers"
