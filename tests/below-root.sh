#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/run.sh belowroot: a Windows program that lies below its game's root folder and reads the folders beside it by
# names that climb there (fixtures/below-root), run from that folder without an image: SW_ROOT in Node and
# tools/run-chrome.mjs (docs/spec/platforms/windows.md#the-drive). Strict, each run's lines must be
# fixtures/below-root/expected.txt (written from what Windows documents for these calls; not run under Wine):
#   Node, twice with SW_SAVES: the second run finds what the first kept, beside the exe and in the user's folder, and
#   nothing it wrote elsewhere below the root; at another place on the drive (SW_EXE); as an image (pisco build)
#   whose files are the same: folders taken by their names, one file out of an archive that is an input of its own
#   (another sha256 than the recipe's is refused), started in the recipe's run.cwd; started in another folder than the
#   exe's, twice with SW_SAVES: what it writes there is kept as well, and nothing below the root but that; not when that
#   is C:\. An exe that is not below the root, and an SW_EXE that ends otherwise, are refused.
#   A program that loads a DLL from a folder that is not below its own (fixtures/below-root/loads), as an image whose
#   recipe names it by its whole path ([code] load), and that recipe's census. One that is not there is refused.
#   Chrome, twice with one profile (skipped without it): the page's &root=.
# Environment: MINGW, CHROME.
set -uo pipefail
root=$(cd "$(dirname "$0")/.." && pwd); cd "$root"
if ! command -v timeout > /dev/null; then timeout() { local s=${1%s}; shift; perl -e 'alarm shift; exec @ARGV or exit 127' "$s" "$@"; }; fi
MINGW=${MINGW:-$HOME/tools/llvm-mingw-20261117-ucrt-ubuntu-22.04-x86_64}
if [ "${1:-}" = can ]; then [ -x "$MINGW/bin/x86_64-w64-mingw32-clang" ] || { echo "no llvm-mingw at MINGW=$MINGW (tools/setup-toolchain.sh mingw)"; exit 1; }; command -v python3 > /dev/null || { echo "no python3 (it writes the test's archive)"; exit 1; }; exit 0; fi
d=out/below-root; rm -rf $d/game $d/given $d/saves $d/saves-start $d/saves-root $d/profile $d/recipe $d/image; mkdir -p $d/recipe; export MINGW SW_STRICT=1
fail() { echo "belowroot: $*"; exit 1; }
exe=$(fixtures/below-root/build.sh $d/game) || fail "fixtures/below-root does not compile"
BASE=windows-x64 tools/build-app.sh "$exe" $d/wasm > $d/build.log 2>&1 || fail "does not build ($d/build.log)"
want=fixtures/below-root/expected.txt; sed 's/: run 1$/: run 2/' $want > $d/want2.txt
same() { diff "$1" "$2" > $d/diff.txt || { echo "belowroot: $3 differs (< ours, > expected):"; head -12 $d/diff.txt; exit 1; }; }
node_() { timeout 60 node web/run-node.mjs $d/wasm/app.wasm "$exe" 2>&1; }

SW_ROOT=$d/game SW_SAVES=$d/saves node_ > $d/node1.txt; same $d/node1.txt $want "Node"
SW_ROOT=$d/game SW_SAVES=$d/saves node_ > $d/node2.txt; same $d/node2.txt $d/want2.txt "Node, the second run"
kept=$(cd $d/saves && find . -type f | LC_ALL=C sort | tr '\n' ' ')
[ "$kept" = "./@c/users/player/appdata/local/below/user.ini ./@game/kept.ini ./@game/start.ini " ] || fail "Node kept other files: $kept"
SW_ROOT=$d/game SW_EXE='C:\GOG Games\Below It\Below\Binaries\Win64\below.exe' node_ > $d/place.txt
same <(sed 1d $d/place.txt) <(sed 1d $want) "Node, at another place on the drive"; [ "$(head -1 $d/place.txt)" = 'root C:\GOG Games\Below It' ] || fail "SW_EXE: the root is not where it says: $(head -1 $d/place.txt)"
out=$(SW_ROOT=$d/game/Engine node_); grep -q 'is not below SW_ROOT' <<< "$out" || fail "an exe that is not below SW_ROOT is not refused"
out=$(SW_ROOT=$d/game SW_EXE='C:\below.exe' node_); grep -q 'not a path on C: that ends in' <<< "$out" || fail "an SW_EXE that ends otherwise is not refused"
# As an image, from a recipe that names the folders it takes, takes one file out of an archive that is an input of its own,
# and says the folder the program starts in
(cd $d/game/Below/Content && python3 -I -m zipfile -c "$root/$d/recipe/content.zip" a.txt)
mkdir -p $d/given && cp -R $d/game/Below $d/game/Engine $d/given/ && rm $d/given/Below/Content/a.txt && echo "not taken" > $d/given/Below/played.sav
sha() { node -e 'console.log(require("crypto").createHash("sha256").update(require("fs").readFileSync(process.argv[1])).digest("hex"))' "$1"; }
zip=$(sha $d/recipe/content.zip)
recipe() { cat > $d/recipe/recipe.toml <<EOF
schema = 1
name = "below"
from = "base/windows-x64:1"
[[input]]
id = "app"
kind = "folder"
file = "../given"
files = ["Below/Binaries/", "Below/Content/", "Engine/"]
built_by = "tests/below-root.sh"
[[input]]
id = "content"
file = "content.zip"
sha256 = "$1"
[[extract]]
kind = "folder"
input = "app"
app = 'C:\Games\Below'
[[extract]]
kind = "cab"
input = "content"
files = ["A.txt"]
to = 'C:\Games\Below\Below\Content'
[run]
exe = 'C:\Games\Below\Below\Binaries\Win64\below.exe'
cwd = '$2'
EOF
}
build() { target/release/pisco build $d/recipe --input content=$d/recipe/content.zip --out $d/image --cache $d/cache > $d/image.log 2>&1; }
recipe ${zip:0:63}$([ "${zip:63}" = 0 ] && echo 1 || echo 0) 'C:\Games\Below\Below\Binaries\Win64'
if build; then fail "an archive with another sha256 than the recipe's is taken"; fi; grep -q "$zip" $d/image.log || fail "a wrong archive is refused without its sha256 ($d/image.log)"
recipe $zip 'C:\Games\Below\Below\Binaries\Win64'; build || fail "pisco build failed ($d/image.log)"
timeout 60 node web/run-node.mjs $d/image > $d/image.txt 2>&1
same <(sed 1d $d/image.txt) <(sed 1d $want) "an image whose recipe says the folder it starts in"
node --input-type=module -e 'import { openImageDir } from "./web/image.mjs";
const [d, zip] = process.argv.slice(1), { config: c, drive } = await openImageDir(d);
if (c.source.inputs?.content !== zip || c.run.cwd !== "C:\\Games\\Below\\Below\\Binaries\\Win64") { console.log(JSON.stringify([c.source, c.run])); process.exit(1); }
if (!drive.node("Games/Below/Below/Content/a.txt") || drive.node("Games/Below/Below/played.sav")) { console.log("a file the recipe does not name is in the image, or one it names is not"); process.exit(1); }' $d/image $zip || fail "the image is not what its recipe says"
# (the program started in another folder says so: the run above is not what the default gives)
recipe $zip 'C:\Games\Below\Below'; build || fail "pisco build failed ($d/image.log)"
out=$(timeout 60 node web/run-node.mjs $d/image 2>&1); grep -qxF 'current folder <root>\Below' <<< "$out" || fail "run.cwd: another folder is not where the program starts: $(sed -n 3p <<< "$out")"
# what it writes there is kept too, and found again: beside the exe, in the folder it started in and in the user's, no other
for n in 1 2; do SW_SAVES=$d/saves-start timeout 60 node web/run-node.mjs $d/image > $d/start$n.txt 2>&1; same <(grep ': run ' $d/start$n.txt) <(grep ': run ' $want | sed "s/1$/$n/") "run.cwd: the counters of run $n"; done
kept=$(cd $d/saves-start && find . -type f | LC_ALL=C sort | tr '\n' ' ')
[ "$kept" = "./@c/games/below/below/saved.log ./@c/games/below/below/start.ini ./@c/users/player/appdata/local/below/user.ini ./@game/kept.ini " ] || fail "run.cwd: other files are kept: $kept"
recipe $zip 'C:\Games\Below\Below\Binaries\Win64'; build || fail "pisco build failed ($d/image.log)"
# (a drive's root is no such folder: it would be the whole drive)
SW_CWD='C:\' SW_SAVES=$d/saves-root timeout 60 node web/run-node.mjs $d/image > $d/root.txt 2>&1; grep -qxF 'the folder it started in: run 1' $d/root.txt || fail "started in C:\\, it does not write there: $(tail -3 $d/root.txt)"
[ -z "$(find $d/saves-root -name start.ini)" ] && [ -n "$(find $d/saves-root -name kept.ini)" ] || fail "started in C:\\: $(cd $d/saves-root && find . -type f | tr '\n' ' ')"
# DLLs in a folder that is neither the exe's nor below it: [code] load by whole paths
l=$d/loads; rm -rf $l; b=$l/app/Below/Binaries/Win64 p=$l/app/Engine/Plugins/Sound s=fixtures/below-root/loads cc=$MINGW/bin/x86_64-w64-mingw32-clang; mkdir -p $b $p $l/recipe
$cc -O2 -shared $s/part.c -o $p/part.dll -Wl,--out-implib,$l/part.lib && $cc -O2 -shared $s/sound.c $l/part.lib -o $p/sound.dll && $cc -O2 $s/loads.c -o $b/loads.exe || fail "fixtures/below-root/loads does not compile"
loads() { printf '%s\n' 'schema = 1' 'name = "below-loads"' 'from = "base/windows-x64:1"' '[[input]]' 'id = "app"' 'kind = "folder"' 'file = "../app"' 'built_by = "tests/below-root.sh"' '[[extract]]' 'kind = "folder"' 'input = "app"' \
  "app = 'C:\Games\Below'" '[run]' "exe = 'C:\Games\Below\Below\Binaries\Win64\loads.exe'" '[code]' "load = ['$1', 'C:\Games\Below\Engine\Plugins\Sound\part.dll']" > $l/recipe/recipe.toml
  target/release/pisco build $l/recipe --out $l/image --cache $d/cache > $l/build.log 2>&1; }
if loads 'C:\Games\Below\Engine\sound.dll'; then fail "[code] load: a DLL that is not there is taken"; fi; grep -q "sound.dll: not on the app's drive" $l/build.log || fail "[code] load: a DLL that is not there: $(tail -1 $l/build.log)"
if loads 'sound.dll'; then fail "[code] load: a DLL that is not beside the exe is taken by its name"; fi; grep -q "given by its whole path" $l/build.log || fail "[code] load: a DLL that is not beside the exe: $(tail -1 $l/build.log)"
loads 'C:\Games\Below\Engine\Plugins\Sound\sound.dll' || fail "[code] load: pisco build failed ($l/build.log)"
timeout 60 node web/run-node.mjs $l/image > $l/got.txt 2>&1; same $l/got.txt <(printf '%s\n' 'play(5): 11' 'sound.dll is where it was loaded from: 1' 'part.dll is beside it: 1' 'the same by another name: 1') "DLLs loaded from another folder"
target/release/pisco census $b/loads.exe --recipe $l/recipe > $l/census.txt 2>&1 || fail "[code] load: pisco census failed: $(tail -1 $l/census.txt)"
grep -q "part.dll!" $l/census.txt && fail "[code] load: pisco census does not know a listed DLL: $(grep "part.dll!" $l/census.txt)"
line="belowroot: $(wc -l < $want | tr -d ' ') lines as expected in Node, twice (what is kept is found again), at another place on the drive and as an image (folders by name, an archive as an input, run.cwd, whose folder's files are kept); DLLs of another folder loaded; two wrong roots refused"

chrome=${CHROME:-}; [ -n "$chrome" ] || { [ "$(uname)" = Darwin ] && chrome="/Applications/Google Chrome.app/Contents/MacOS/Google Chrome" || chrome=$(command -v google-chrome || true); }
if [ -z "$chrome" ] || [ ! -x "$chrome" ]; then echo "$line; the page not run: no Chrome"; exit 0; fi
port=$(node -e 'const s=require("net").createServer().listen(0,"127.0.0.1",()=>{const p=s.address().port;s.close(()=>console.log(p))})')
for n in 1 2; do
  CHROME=$chrome SW_ROOT=$d/game PORT=$port CHROME_PROFILE=$d/profile TIMEOUT=120 node tools/run-chrome.mjs $d/wasm/app.wasm "$exe" > $d/chrome$n.log 2>&1 || fail "the page, run $n, ended with $? ($d/chrome$n.log): $(tail -2 $d/chrome$n.log)"
  # (the page's own lines aside: its GPU, its storage)
  tr -d '\r' < $d/chrome$n.log | grep -v '^gpu: \|^storage: \|^$' > $d/chrome$n.txt
done
same $d/chrome1.txt $want "Chrome"; same $d/chrome2.txt $d/want2.txt "Chrome, the second run"
CHROME=$chrome PORT=$port TIMEOUT=120 node tools/run-chrome.mjs $d/image > $d/chrome3.log 2>&1 || fail "the page, the image, ended with $? ($d/chrome3.log): $(tail -2 $d/chrome3.log)"
tr -d '\r' < $d/chrome3.log | grep -v '^gpu: \|^storage: \|^$' > $d/chrome3.txt; same <(sed '1,/^root /d' $d/chrome3.txt) <(sed 1d $want) "Chrome, the image"
rm -rf $d/profile
echo "$line; and in Chrome, twice, and the image"
