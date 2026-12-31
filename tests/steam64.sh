#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/steam64.sh: the 64-bit library `steam` (rt/windows-x64/steam.c): fixtures/steam64, a 64-bit program whose image names
# Steam's app 1, which is no game, so that Steam, where there is one, refuses it. In Node, strict:
#   1. the answer is no, with the program's lines fixtures/steam64/refused.txt; its own steam_appid.txt (480, an app
#      everyone has) changes nothing, nor does the environment
#   2. after a yes: fixtures/steam64/accepted.txt, and a method or an interface that nothing answers stops the run with its
#      name, without SW_STRICT too. So does a function nothing answers (SteamAPI_InitFlat), with nobody to ask. The yes comes from a stand-in for pisco-steam (yes to app 1 only) in a copy of the hosts, as in tests/steam.sh
#   3. with nobody to ask, and from a folder, it is a no
#   4. each check asks for itself: after a yes to SteamAPI_RestartAppIfNecessary and then a no, SteamAPI_Init fails, and
#      after a yes to both and then a no, SteamAPI_Init fails when the program ended the API and starts it again
#   5. the DLL by another name: without ".dll" in the program's import table it is the library all the same, and in an app
#      without the library, from a DLL nothing answers for, a function of Steam's stops the run by its name
# What the hosts take for a yes, the page and the local server are the same for both widths: tests/steam.sh. Needs
# llvm-mingw (MINGW) and wasi-sdk. About 10 s once built.
set -uo pipefail
root=$(cd "$(dirname "$0")/.." && pwd); cd "$root"
T=out/steam64; mkdir -p $T; bad=0
no() { echo "steam64: $*"; bad=1; }
cargo build -q --release -p pisco -p pisco-lifter || { echo "steam64: cargo build failed"; exit 1; }
P=$root/target/release/pisco
fixtures/steam64/build.sh $T > /dev/null || { echo "steam64: the fixture does not compile"; exit 1; }
$P build fixtures/steam64 --out $T/image > $T/build.log 2>&1 || { echo "steam64: pisco build failed:"; tail -4 $T/build.log; exit 1; }
export SW_STRICT=1
C=$root/$T/copy; rm -rf "$C"; mkdir -p "$C/bin"; cp -r web "$C/web"
lines() { # name, expected, the run's output: the program's own lines
  grep -v '^pisco: ' "$3" > "$3.lines"
  cmp -s "$3.lines" "$2" || { no "$1 differs from $2 (< ours, > expected):"; diff "$3.lines" "$2" | head -8; }
}
copy() { timeout 60 node "$C/web/run-node.mjs" "$@"; }

# 1. no
SteamAppId=1 SteamGameId=1 timeout 60 $P run $T/image > $T/no.txt 2>&1; [ $? = 1 ] || no "refused, the program did not end with 1"
lines "refused" fixtures/steam64/refused.txt $T/no.txt
grep -q '^pisco: Steam: app 1: no: ' $T/no.txt || no "the log does not say that Steam was asked about app 1: $(grep Steam: $T/no.txt | head -2)"
# 3. nobody to ask
copy $T/image > $T/none.txt 2>&1; lines "with no program to ask, it" fixtures/steam64/refused.txt $T/none.txt
stops() { # argument, what the log names: as a player runs it, without SW_STRICT
  (unset SW_STRICT; copy $T/image $1) > $T/stop.txt 2>&1 && no "$1: the run did not stop"; grep -qF "$2" $T/stop.txt || no "$1: not stopped by name: $(tail -2 $T/stop.txt)"
}
stops flat 'steam_api64.dll!SteamAPI_InitFlat'
# 2. yes
printf '#!/bin/sh\n[ "$1" = 1 ] && { echo "pisco-steam: accepted 1"; exit 0; }; echo "pisco-steam: no $1: refused"; exit 1\n' > "$C/bin/pisco-steam"; chmod +x "$C/bin/pisco-steam"
copy $T/image > $T/yes.txt 2>&1 || no "accepted, the program did not end with 0"
lines "accepted" fixtures/steam64/accepted.txt $T/yes.txt
stops flat 'steam_api64.dll!SteamAPI_InitFlat'; stops unanswered 'steam_api64.dll!ISteamApps_#6'; stops licence 'steam_api64.dll!ISteamUser_#18'
stops other 'the interface SteamUser022 is not known here'
grep -q '^pisco: steam_api64: SteamUser023 asked for the user 0, who is not there$' $T/yes.txt || no "the log does not say that a user who is not there was asked for"
# 4. a stand-in that says yes so many times, then no
times() { rm -f "$C/asked"; printf '#!/bin/sh\nprintf x >> "%s"; [ "$1" = 1 ] && [ "$(wc -c < "%s")" -le %d ] && { echo "pisco-steam: accepted 1"; exit 0; }; echo "pisco-steam: no $1: refused"; exit 1\n' "$C/asked" "$C/asked" $1 > "$C/bin/pisco-steam"; chmod +x "$C/bin/pisco-steam"; }
mv "$C/bin/pisco-steam" "$C/bin/yes"; times 1   # SteamAPI_RestartAppIfNecessary's yes is not Init's
copy $T/image > $T/once.txt 2>&1; [ $? = 1 ] || no "a yes, then a no: the program did not end with 1"
sed 's/again by Steam: 1$/again by Steam: 0/' fixtures/steam64/refused.txt > $T/once.expected; lines "after a yes, then a no, it" $T/once.expected $T/once.txt
times 2   # nor is Init's yes the next Init's, after SteamAPI_Shutdown
copy $T/image > $T/twice.txt 2>&1; sed 's/^started again after the end: 0; user 1$/started again after the end: 1; user 0/' fixtures/steam64/accepted.txt > $T/twice.expected; lines "after two yeses, then a no, it" $T/twice.expected $T/twice.txt
mv "$C/bin/yes" "$C/bin/pisco-steam"
# 3. from a folder: the module alone, with the stand-in there
wasm=$(node -e 'const fs = require("fs"), d = process.argv[1], b = (x) => `${d}/blobs/sha256/${x.slice(7)}`, j = (f) => JSON.parse(fs.readFileSync(f));
  console.log(b(j(b(j(`${d}/index.json`).manifests[0].digest)).layers.find((l) => l.annotations["org.pisco.layer.role"] === "module").digest))' $T/image)
copy "$wasm" $T/steam64.exe > $T/folder.txt 2>&1; grep -q '^SteamAPI_Init: 1 ' $T/folder.txt && grep -q '^to be started again by Steam: 1' $T/folder.txt && grep -q 'Steam: not asked: no image' $T/folder.txt || no "a run from a folder: $(grep Steam $T/folder.txt | head -3)"
# 5. other names of the DLL, of the same length in the program's bytes
named() { node -e 'const fs = require("fs"), [from, to, name] = process.argv.slice(1), b = fs.readFileSync(from), at = b.indexOf("steam_api64.dll\0");
  if (at < 0 || b.indexOf("steam_api64.dll\0", at + 1) >= 0) { console.error("steam64: the DLL is not named once"); process.exit(1); } b.write(name.padEnd(15, "\0"), at, "latin1"); fs.writeFileSync(to, b)' $T/steam64.exe "$1" "$2"; }
named $T/bare.exe steam_api64 && $P build fixtures/steam64 --input program=$T/bare.exe --out $T/bare > $T/bare.log 2>&1 || no "the program that names steam_api64 without .dll does not build: $(tail -1 $T/bare.log)"
(unset SW_STRICT; timeout 60 $P run $T/bare) > $T/bare.txt 2>&1; lines "with the DLL named without .dll, it" fixtures/steam64/refused.txt $T/bare.txt
mkdir -p $T/without; sed -e '/^libraries = /d' -e '/^steam = /d' -e '/^\[dll\]/,$d' fixtures/steam64/recipe.toml > $T/without/recipe.toml
named $T/without.exe other_api64.dll && $P build $T/without --input program=$T/without.exe --input game=fixtures/steam/game --out $T/without/image > $T/without.log 2>&1 || no "the program without the library does not build: $(tail -1 $T/without.log)"
(unset SW_STRICT; timeout 60 $P run $T/without/image) > $T/without.txt 2>&1 && no "without the library the run did not stop"
grep -qF 'import not implemented: other_api64.dll!SteamAPI_RestartAppIfNecessary' $T/without.txt || no "without the library, not stopped by name: $(tail -2 $T/without.txt)"
[ $bad = 0 ] && echo "steam64: a no gives the $(wc -l < fixtures/steam64/refused.txt | tr -d ' ') lines of refused.txt, a stand-in's yes the $(wc -l < fixtures/steam64/accepted.txt | tr -d ' ') of accepted.txt; with nobody to ask, from a folder and after a yes that was given once or twice it is a no;  a function, two methods and an interface nothing answers stop it by name, and so does a function in an app without the library;  the DLL named without .dll is the library"
exit $bad
