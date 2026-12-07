#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# daggerfall-dir.sh <Steam's DAGGER folder> <out folder>: a folder FALL.EXE runs from under pisco, outside the
# repository: links to the game's files (its data is copyrighted: never copy it into the repository) and an
# HMISET.CFG of its own. SOUND=none (default) says no sound device, so the game loads none of HMI's drivers.
# SOUND=steam keeps Steam's sound settings and uses the lifted HMI drivers (docs/daggerfall.md).
# Then: tools/build-app.sh <out folder>/FALL.EXE out/daggerfall and
#   node web/run-node.mjs out/daggerfall/app.wasm <out folder>/FALL.EXE z.cfg
set -euo pipefail
src=${1:?Steam DAGGER folder, e.g. ".../The Elder Scrolls Daggerfall/DF/DAGGER"}; out=${2:?out folder}
[ -f "$src/FALL.EXE" ] || { echo "no FALL.EXE in $src" >&2; exit 1; }
mkdir -p "$out"
[ ! "$src" -ef "$out" ] || { echo "the run directory must be separate from the Steam folder" >&2; exit 1; }
case ${SOUND:-none} in
  none)
    [ ! -d "$out/HMISET.CFG" ] || { echo "HMISET.CFG in the run directory is a directory" >&2; exit 1; }
    cfg=$(mktemp "$out/.HMISET.CFG.XXXXXX")
    trap 'rm -f -- "$cfg"' EXIT
    printf '[DIGITAL]\r\nDeviceName  = No Digital Device\r\nDeviceIRQ   = 0\r\nDeviceDMA   = 0\r\nDevicePort  = 0\r\nDeviceID    = -1\r\n\r\n[MIDI]\r\nDeviceName  = No MIDI Device\r\nDevicePort  = 0\r\nDeviceID    = -1\r\n' > "$cfg"
    mv -f -- "$cfg" "$out/HMISET.CFG"
    ;;
  steam) ln -sfn "$(realpath "$src/HMISET.CFG")" "$out/HMISET.CFG" ;;
  *) echo "SOUND is none or steam" >&2; exit 1 ;;
esac
for f in "$src"/*; do n=$(basename "$f"); [ "$n" = HMISET.CFG ] && continue; ln -sfn "$(realpath "$f")" "$out/$n"; done
echo "$out: $(ls "$out" | wc -l) entries; HMISET.CFG: ${SOUND:-none}"
