#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/run.sh bigfile: a file of more than 4 GiB, as a game's pack is, in an app run from a folder. The file has 7.66 GB,
# is a hole but for some marks (tests/big-file.mjs: under 1 MiB on the disk), is made here and removed at the end.
# fixtures/bigread (a 64-bit Windows program of our own) reads ranges around 2 GiB, 4 GiB and the end, by
# SetFilePointerEx and ReadFile and by overlapped reads with GetOverlappedResult; past the end is ERROR_HANDLE_EOF; and
# it tells the size and the position by the functions that have them in one part or two. In Node, and in headless
# Chrome (skipped without it), where the server is asked for pieces. What is expected is what Node reads of the file
# itself. Environment: MINGW, CHROME.
set -uo pipefail
root=$(cd "$(dirname "$0")/.." && pwd); cd "$root"
MINGW=${MINGW:-$HOME/tools/llvm-mingw-20261117-ucrt-ubuntu-22.04-x86_64}
if [ "${1:-}" = can ]; then [ -x "$MINGW/bin/x86_64-w64-mingw32-clang" ] || { echo "no llvm-mingw at MINGW=$MINGW (tools/setup-toolchain.sh mingw)"; exit 1; }; exit 0; fi
if ! command -v timeout > /dev/null; then timeout() { local s=${1%s}; shift; perl -e 'alarm shift; exec @ARGV or exit 127' "$s" "$@"; }; fi
d=out/big-file; mkdir -p $d/stage; export MINGW SW_STRICT=1
trap 'rm -f $d/stage/big.pak' EXIT
fail() { echo "bigfile: $*"; exit 1; }
fixtures/bigread/build.sh $d/stage > $d/build.log 2>&1 || fail "fixtures/bigread did not compile ($d/build.log)"
BASE=windows-x64 tools/build-app.sh $d/stage/bigread.exe $d/wasm > $d/lift.log 2>&1 || fail "fixtures/bigread did not build ($d/lift.log)"
made=$(node tests/big-file.mjs make $d/stage/big.pak) || fail "the file could not be made"
size=$(node tests/big-file.mjs size); read -ra ranges <<< "$(node tests/big-file.mjs ranges)"
node tests/bigapp.mjs ranges $d/stage/big.pak "${ranges[@]}" > $d/want-ranges.txt
{ echo "overlapped $size error 38"; sed 's/^range/overlapped/' $d/want-ranges.txt | sed '1!G;h;$!d'; } > $d/want-overlapped.txt
G=4294967296; echo "size $size $size $size $size $size
at $((size - 5000000000)) $((size - 1000000000)) $((G + 7)) $((G - 1)) $((G + 2))" > $d/want-size.txt
run() { # <node|chrome> <args...>
  local how=$1; shift
  if [ "$how" = node ]; then timeout 120 node web/run-node.mjs $d/wasm/app.wasm $d/stage/bigread.exe "$@" 2>&1
  else CHROME="$chrome" PORT=0 TIMEOUT=120 node tools/run-chrome.mjs $d/wasm/app.wasm $d/stage/bigread.exe "$@" 2>&1 | tr -d '\r' | grep -v '^gpu: \|^storage: \|^$'; fi
}
all() { # <node|chrome>
  run "$1" size big.pak > $d/$1-size.txt
  run "$1" ranges big.pak "${ranges[@]}" > $d/$1-ranges.txt
  run "$1" overlapped big.pak "${ranges[@]}" "$size" 16 > $d/$1-overlapped.txt
  local w; for w in size ranges overlapped; do diff $d/$1-$w.txt $d/want-$w.txt > $d/diff.txt || { echo "bigfile: $1, $w differs (< ours, > expected):"; head -12 $d/diff.txt; exit 1; }; done
}
all node
line="bigfile: a file of $made: its size and place by each call that tells them, $((${#ranges[@]} / 2)) ranges and as many overlapped reads around 2 GiB, 4 GiB and its end, and one past it, as expected in Node"
chrome=${CHROME:-}; [ -n "$chrome" ] || { [ "$(uname)" = Darwin ] && chrome="/Applications/Google Chrome.app/Contents/MacOS/Google Chrome" || chrome=$(command -v google-chrome || true); }
if [ -z "$chrome" ] || [ ! -x "$chrome" ]; then echo "$line; the page not run: no Chrome"; exit 0; fi
all chrome
echo "$line and in Chrome"
