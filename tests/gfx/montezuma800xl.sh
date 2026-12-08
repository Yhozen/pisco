#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/gfx/montezuma800xl.sh: Montezuma's Revenge on the Atari 800XL (docs/montezumas-revenge.md), when its cartridge is
# there (MONTEZUMA_800XL_ROM). Its recipe built by `pisco build` (the image's config the spec's), then its session
# (sessions/first-rooms.json) played by `pisco run` from power-on to its end. With the oracle there (atari800:
# tools/setup-toolchain.sh atari800) the same session is played on it and the pictures are measured against its:
# how many frames are the oracle's (the runtime does the OS's work itself and does not count ANTIC's DMA yet, so not
# all of them are; this measures, it does not fail).
set -euo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd); cd "$root"
D=${A800_DIR:-$HOME/tools/atari800}; d=out/montezuma800xl; mkdir -p $d
rom=$MONTEZUMA_800XL_ROM r=recipes/montezumas-revenge-800xl s=recipes/montezumas-revenge-800xl/sessions/first-rooms.json
target/release/pisco build $r --input rom="$rom" --out $d/image > $d/image.log 2>&1 || { echo "pisco build failed ($d/image.log)"; exit 1; }
node tools/check-config.mjs $d/image > $d/check-config.log 2>&1 || { echo "the image's config is not the spec's ($d/check-config.log)"; exit 1; }
SW_SESSION=$s SW_DUMP_RAW=$d/pisco.rgba SW_CLOCK=16667 timeout 600 target/release/pisco run $d/image > $d/run.log 2>&1 || { echo "pisco run failed ($d/run.log)"; tail -3 $d/run.log; exit 1; }
frames=$(grep -o 'session done: [0-9]* steps, [0-9]* frames' $d/run.log | grep -o '[0-9]* frames' | cut -d' ' -f1)
[ -n "$frames" ] || { echo "the session did not reach its end ($d/run.log)"; exit 1; }
echo "session: $frames frames, to its end"
if [ -x "$D/harness" ]; then
  A800_DIR=$D python3 -I tools/oracle-atari800/oracle.py "$rom" "$frames" $d/oracle $s > $d/oracle.log 2>&1 || { echo "atari800 did not play the session ($d/oracle.log)"; exit 1; }
  echo -n "against atari800: "; python3 -I tools/oracle-atari800/compare.py $d/oracle $d/pisco.rgba
else echo "no oracle to measure against (tools/setup-toolchain.sh atari800)"; fi
rm -f $d/pisco.rgba
