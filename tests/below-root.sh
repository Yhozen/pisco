#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/run.sh belowroot: a Windows program that lies below its game's root folder and reads the folders beside it by
# names that climb there (fixtures/below-root), run from that folder without an image: SW_ROOT in Node and
# tools/run-chrome.mjs (docs/spec/platforms/windows.md#the-drive). Strict, each run's lines must be
# fixtures/below-root/expected.txt (written from what Windows documents for these calls; not run under Wine):
#   Node, twice with SW_SAVES: the second run finds what the first kept, beside the exe and in the user's folder, and
#   nothing it wrote elsewhere below the root; at another place on the drive (SW_EXE); as an image (pisco build) with
#   SW_CWD, whose files are the same. An exe that is not below the root, and an SW_EXE that ends otherwise, are refused.
#   Chrome, twice with one profile (skipped without it): the page's &root=.
# Environment: MINGW, CHROME.
set -uo pipefail
root=$(cd "$(dirname "$0")/.." && pwd); cd "$root"
if ! command -v timeout > /dev/null; then timeout() { local s=${1%s}; shift; perl -e 'alarm shift; exec @ARGV or exit 127' "$s" "$@"; }; fi
MINGW=${MINGW:-$HOME/tools/llvm-mingw-20261117-ucrt-ubuntu-22.04-x86_64}
if [ "${1:-}" = can ]; then [ -x "$MINGW/bin/x86_64-w64-mingw32-clang" ] || { echo "no llvm-mingw at MINGW=$MINGW (tools/setup-toolchain.sh mingw)"; exit 1; }; exit 0; fi
d=out/below-root; rm -rf $d/game $d/saves $d/profile $d/recipe $d/image; mkdir -p $d/recipe; export MINGW SW_STRICT=1
fail() { echo "belowroot: $*"; exit 1; }
exe=$(fixtures/below-root/build.sh $d/game) || fail "fixtures/below-root does not compile"
BASE=windows-x64 tools/build-app.sh "$exe" $d/wasm > $d/build.log 2>&1 || fail "does not build ($d/build.log)"
want=fixtures/below-root/expected.txt; sed 's/: run 1$/: run 2/' $want > $d/want2.txt
same() { diff "$1" "$2" > $d/diff.txt || { echo "belowroot: $3 differs (< ours, > expected):"; head -12 $d/diff.txt; exit 1; }; }
node_() { timeout 60 node web/run-node.mjs $d/wasm/app.wasm "$exe" 2>&1; }

SW_ROOT=$d/game SW_SAVES=$d/saves node_ > $d/node1.txt; same $d/node1.txt $want "Node"
SW_ROOT=$d/game SW_SAVES=$d/saves node_ > $d/node2.txt; same $d/node2.txt $d/want2.txt "Node, the second run"
kept=$(cd $d/saves && find . -type f | LC_ALL=C sort | tr '\n' ' ')
[ "$kept" = "./@c/users/player/appdata/local/below/user.ini ./@game/kept.ini " ] || fail "Node kept other files: $kept"
SW_ROOT=$d/game SW_EXE='C:\GOG Games\Below It\Below\Binaries\Win64\below.exe' node_ > $d/place.txt
same <(sed 1d $d/place.txt) <(sed 1d $want) "Node, at another place on the drive"; [ "$(head -1 $d/place.txt)" = 'root C:\GOG Games\Below It' ] || fail "SW_EXE: the root is not where it says: $(head -1 $d/place.txt)"
out=$(SW_ROOT=$d/game/Engine node_); grep -q 'is not below SW_ROOT' <<< "$out" || fail "an exe that is not below SW_ROOT is not refused"
out=$(SW_ROOT=$d/game SW_EXE='C:\below.exe' node_); grep -q 'not a path on C: that ends in' <<< "$out" || fail "an SW_EXE that ends otherwise is not refused"
printf 'schema = 1\nname = "below"\nfrom = "base/windows-x64:1"\n[[input]]\nid = "app"\nkind = "folder"\nfile = "../game"\nbuilt_by = "tests/below-root.sh"\n[[extract]]\nkind = "folder"\ninput = "app"\napp = '"'"'C:\\Games\\Below'"'"'\n[run]\nexe = '"'"'C:\\Games\\Below\\Below\\Binaries\\Win64\\below.exe'"'"'\n' > $d/recipe/recipe.toml
target/release/pisco build $d/recipe --out $d/image --cache $d/cache > $d/image.log 2>&1 || fail "pisco build failed ($d/image.log)"
SW_CWD='C:\Games\Below\Below\Binaries\Win64' timeout 60 node web/run-node.mjs $d/image > $d/image.txt 2>&1
same <(sed 1d $d/image.txt) <(sed 1d $want) "an image with SW_CWD"
line="belowroot: $(wc -l < $want | tr -d ' ') lines as expected in Node, twice (what is kept is found again), at another place on the drive and as an image; two wrong roots refused"

chrome=${CHROME:-}; [ -n "$chrome" ] || { [ "$(uname)" = Darwin ] && chrome="/Applications/Google Chrome.app/Contents/MacOS/Google Chrome" || chrome=$(command -v google-chrome || true); }
if [ -z "$chrome" ] || [ ! -x "$chrome" ]; then echo "$line; the page not run: no Chrome"; exit 0; fi
port=$(node -e 'const s=require("net").createServer().listen(0,"127.0.0.1",()=>{const p=s.address().port;s.close(()=>console.log(p>64000?p-1000:p))})')
for n in 1 2; do
  CHROME=$chrome SW_ROOT=$d/game PORT=$port CHROME_PROFILE=$d/profile TIMEOUT=120 node tools/run-chrome.mjs $d/wasm/app.wasm "$exe" > $d/chrome$n.log 2>&1 || fail "the page, run $n, ended with $? ($d/chrome$n.log): $(tail -2 $d/chrome$n.log)"
  # (the page's own lines aside: its GPU, its storage)
  tr -d '\r' < $d/chrome$n.log | grep -v '^gpu: \|^storage: \|^$' > $d/chrome$n.txt
done
same $d/chrome1.txt $want "Chrome"; same $d/chrome2.txt $d/want2.txt "Chrome, the second run"
rm -rf $d/profile
echo "$line; and in Chrome, twice"
