#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# arena-dir.sh <Steam's ARENA folder> <out folder>: a folder Arena's ACD.EXE runs from under pisco, outside the
# repository: links to the game's files (its data is copyrighted: never copy it into the repository) and ACD.EXE with
# PKLITE's compression undone (tools/unpklite.mjs: the lifter reads the program itself, not its decompressor).
# The original is kept as ACD.PKL. docs/arena.md.
set -euo pipefail
src=${1:?Steam ARENA folder, e.g. ".../steamapps/common/The Elder Scrolls Arena/ARENA"}; out=${2:?out folder}
[ -f "$src/ACD.EXE" ] || { echo "no ACD.EXE in $src" >&2; exit 1; }
mkdir -p "$out"
[ ! "$src" -ef "$out" ] || { echo "the run directory must be separate from the Steam folder" >&2; exit 1; }
here=$(cd "$(dirname "$0")" && pwd)
for f in "$src"/*; do n=$(basename "$f"); [ "$n" = ACD.EXE ] && continue; ln -sfn "$(realpath "$f")" "$out/$n"; done
ln -sfn "$(realpath "$src/ACD.EXE")" "$out/ACD.PKL"
rm -f "$out/ACD.EXE"
node "$here/unpklite.mjs" "$src/ACD.EXE" "$out/ACD.EXE"
echo "$out: $(ls "$out" | wc -l) entries"
