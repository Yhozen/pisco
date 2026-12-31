#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/dotnet.sh fixture | game: a .NET Framework app on base/dotnet (docs/dotnet.md), from the repository's root.
#   fixture  fixtures/dotnet-hello, ours: compiled here for .NET Framework 4 by the .NET SDK's compiler, built by
#            `pisco build`, run in Node and in headless Chrome
#   game     Hammerwatch from its recipe and the user's own copy: its session in Node, on the virtual clock
# Environment: DOTNET (the .NET 8 SDK's `dotnet`, default the one of tools/setup-toolchain.sh dotnet), HAMMERWATCH_DIR
set -uo pipefail
dotnet=${DOTNET:-${TOOLS:-$HOME/tools}/dotnet/dotnet}
image() { # recipe's folder, image, log, input...
  local r=$1 i=$2 log=$3; shift 3
  target/release/pisco build "$r" --out "$i" "$@" > "$log" 2>&1 || { echo "pisco build failed ($log)"; tail -3 "$log"; return 1; }
  node tools/check-config.mjs "$i" > "$log.config" 2>&1 || { echo "its config does not conform to docs/spec/config.schema.json:"; tail -3 "$log.config"; return 1; }
}
fixture() {
  local d=out/dotnet-hello rc hashes
  node tools/gen-dotnet-natives.mjs --check || return 1
  mkdir -p $d/glsl; rm -f $d/glsl/*
  # the shader translator alone: what it must translate and what it must refuse; Chrome compiles what it wrote
  ${CC:-cc} -std=gnu2x -w -o $d/glsl/run tests/dotnet-glsl.c -lm > $d/glsl/cc.log 2>&1 || { echo "tests/dotnet-glsl.c did not compile ($d/glsl/cc.log)"; return 1; }
  $d/glsl/run $d/glsl > $d/glsl/run.log || { echo "the shader translator:"; cat $d/glsl/run.log; return 1; }
  node tests/wgsl-chrome.mjs $d/glsl > $d/glsl/chrome.log 2>&1 || { echo "Chrome refuses what the shader translator wrote:"; head -5 $d/glsl/chrome.log; return 1; }
  DOTNET_ROOT=$(dirname "$dotnet") DOTNET_CLI_TELEMETRY_OPTOUT=1 DOTNET_NOLOGO=1 "$dotnet" build fixtures/dotnet-hello/hello.csproj -c Release \
    -o $d/bin "-p:BaseIntermediateOutputPath=$PWD/$d/obj/" -v q > $d/compile.log 2>&1 || { echo "the C# compiler failed ($d/compile.log)"; tail -3 $d/compile.log; return 1; }
  rm -rf $d/root $d/saves; mkdir -p $d/root; cp $d/bin/hello.exe $d/root/; cp -r fixtures/dotnet-hello/data $d/root/
  image fixtures/dotnet-hello out/images/dotnet-hello $d/image.log || return 1
  SW_SAVES=$d/saves timeout 60 node web/run-node.mjs out/images/dotnet-hello > $d/node.log 2>&1; rc=$?
  { [ $rc = 7 ] && grep -qx 'all ok' $d/node.log; } || { echo "in Node: exit status $rc, not 7, or a check that is not ok ($d/node.log):"; grep -v ': ok$' $d/node.log | tail -4; return 1; }
  grep -q '; 0 of the records were inconsistent' $d/node.log || { echo "the GPU records are not consistent ($d/node.log)"; return 1; }
  hashes=$(cd $d/saves && find . -type f | sort | paste -sd' ')
  [ "$hashes" = "./@game/kept/c.txt ./@game/kept/deep/a.txt ./@game/kept/open.txt" ] || { echo "kept: ${hashes:-nothing}"; return 1; }
  # a swap interval waits for the display's refreshes where the host counts them: 120 of 58 a second are 2.07 s, by the clock 2.00
  DISPLAY_HZ=58 timeout 60 node --import ./tests/display.mjs web/run-node.mjs out/images/dotnet-hello paced > $d/paced.log 2>&1 || { echo "paced: exit status $? ($d/paced.log)"; return 1; }
  for every in 1 4; do
    ms=$(sed -n "s/^paced: interval $every \([0-9]*\) ms.*/\1/p" $d/paced.log)
    [ -n "$ms" ] && [ $ms -ge 2035 ] && [ $ms -le 2400 ] || { echo "at 58 Hz, 120 refreshes at a swap interval of $every took ${ms:-no} ms, not 2,035 to 2,400 ($d/paced.log)"; return 1; }
  done
  # with a file out of an archive that is an input of its own: the image says which bytes that was (source.inputs)
  rm -rf $d/second; mkdir -p $d/second; echo "a note" > $d/second/note.txt; touch -t 202601020304 $d/second/note.txt; (cd $d/second && python3 -I -m zipfile -c more.zip note.txt) || return 1
  { sed 's|^file = .*|file = "../root"|' fixtures/dotnet-hello/recipe.toml; cat <<'EOF'; } > $d/second/recipe.toml
[[input]]
id = "more"
file = "more.zip"
built_by = "tests/dotnet.sh"
[[extract]]
kind = "cab"
input = "more"
files = ["note.txt"]
to = 'C:\Hello'
EOF
  image $d/second $d/second/image $d/second.log --input more=$d/second/more.zip || return 1
  node --input-type=module -e 'import fs from "node:fs"; import { createHash } from "node:crypto"; import { openImageDir } from "./web/image.mjs";
const [one, two, zip] = process.argv.slice(1), a = await openImageDir(one), b = await openImageDir(two), sha = createHash("sha256").update(fs.readFileSync(zip)).digest("hex");
const no = (t) => { console.log(t); process.exit(1); };
if (a.config.source.inputs) no("an image made from one input names others");
if (JSON.stringify(b.config.source.inputs) !== JSON.stringify({ more: sha })) no(`an archive that is an input of its own: the image names ${JSON.stringify(b.config.source.inputs)}, not ${sha}`);
if (!b.drive.node("Hello/note.txt")) no("an archive that is an input of its own: its file is not in the image");' out/images/dotnet-hello $d/second/image $d/second/more.zip || return 1
  # in Chrome: the same checks, and every frame the picture first recorded (hello.cs draws the same each time)
  PAGE='hash=1' TIMEOUT=90 node tools/run-chrome.mjs out/images/dotnet-hello > $d/chrome.log 2>&1
  grep -q 'all ok' $d/chrome.log || { echo "in Chrome: not every check is ok ($d/chrome.log):"; tail -3 $d/chrome.log; return 1; }
  hashes=$(grep -o 'gpu frame [0-9]* [0-9a-f]*' $d/chrome.log | awk '{print $4}' | sort | uniq -c | awk '{print $1 "x" $2}' | paste -sd' ')
  [ "$hashes" = 30x5fd24885 ] || { echo "in Chrome the frames are ${hashes:-not there}, not 30 of 5fd24885 ($d/chrome.log)"; return 1; }
  echo "dotnet-hello: $(grep -c ': ok$' $d/node.log) checks ok in Node and in Chrome, 30 frames there as recorded; the shader translator's: $(tail -1 $d/glsl/chrome.log)"
}
game() {
  local d=out/hammerwatch want='session done: 50 steps, 1046 frames'
  mkdir -p $d; rm -rf $d/saves
  image recipes/hammerwatch $d/image $d/image.log --input game="$HAMMERWATCH_DIR" || return 1
  SW_CLOCK=16667 SW_SAVES=$d/saves SW_SESSION=recipes/hammerwatch/sessions/first-floor.json timeout 300 node web/run-node.mjs $d/image > $d/run.log 2>&1 \
    || { echo "it ended with an error ($d/run.log):"; tail -3 $d/run.log; return 1; }
  grep -q "$want" $d/run.log || { echo "not \"$want\" ($d/run.log)"; tail -3 $d/run.log; return 1; }
  grep -q '; 0 of the records were inconsistent' $d/run.log || { echo "the GPU records are not consistent ($d/run.log)"; return 1; }
  # (its draws at each checkpoint, as first recorded: the same on every run)
  grep -o 'checkpoint [a-z]* frame [0-9]*: [0-9]* draws' $d/run.log > $d/checkpoints.txt
  [ -z "${HAMMERWATCH_RECORD:-}" ] || cp $d/checkpoints.txt recipes/hammerwatch/traces/first-floor.txt
  diff $d/checkpoints.txt recipes/hammerwatch/traces/first-floor.txt || { echo "the checkpoints are not the ones recorded (< this run, > recorded)"; return 1; }
  echo "hammerwatch: its first floor's session, 8 checkpoints as recorded, 1,046 frames"
}
case ${1:-} in
  can) [ -x "$dotnet" ] || { echo "no .NET SDK at $dotnet (tools/setup-toolchain.sh dotnet)"; exit 1; }
       command -v "${CC:-cc}" > /dev/null || { echo "no C compiler for this machine (cc, or CC)"; exit 1; }
       command -v python3 > /dev/null || { echo "no python3, which writes an archive"; exit 1; } ;;
  fixture | game) "$1" ;;
  *) echo "usage: tests/dotnet.sh fixture | game"; exit 2 ;;
esac
