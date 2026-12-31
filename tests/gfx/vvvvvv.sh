#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/gfx/vvvvvv.sh: VVVVVV 2.4.4 (Windows x86, SDL 2 on Direct3D 9; docs/vvvvvv.md) from the user's installed folder
# VVVVVV_DIR (default ~/games/VVVVVV) in Node, strict, on the virtual clock: the `play` session, from the first start
# through the intro to a save and back into it. Builds out/img-vvvvvv (the first build: about 3 minutes on 4 cores).
# Passes when the session ends with exit code 0, every checkpoint of it was reached, the null back end finds every
# record consistent, and the game's save (qsave.vvv) is in the saves folder. The clock moves 8.333 ms a frame: SDL gives
# DirectSound 10 ms at a time, and with a longer step the recorded sound has holes (docs/vvvvvv.md#sound). Not checked:
# what Continue loads (the last checkpoint is reached by time), and the pictures and the sound against Wine's (done by
# hand, docs/vvvvvv.md).
set -uo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd); cd "$root"
img=out/img-vvvvvv; log=out/vvvvvv.play.log; saves=out/vvvvvv-saves-play; session=recipes/vvvvvv/sessions/play.json
target/release/pisco build recipes/vvvvvv --input "game=${VVVVVV_DIR:-$HOME/games/VVVVVV}" --out $img > out/vvvvvv.build.log 2>&1 || { echo "the build failed:"; tail -3 out/vvvvvv.build.log; exit 1; }
rm -rf $saves; start=$(date +%s)
SW_STRICT=1 SW_CLOCK=8333 timeout 300 target/release/pisco run $img --session $session --saves $saves > $log 2>&1; code=$?
[ $code = 0 ] || { echo "the session ended with exit code $code:"; tail -4 $log | cut -c1-300; exit 1; }
want=$(grep -c '"shot"' $session); got=$(grep -c '^pisco: checkpoint ' $log)
[ "$got" = "$want" ] || { echo "$got of the session's $want checkpoints were reached ($log)"; exit 1; }
gpu=$(grep '^pisco: gpu (null back end)' $log)
grep -q ' 0 of the records were inconsistent' <<<"$gpu" || { echo "the null back end found records it could not use: $gpu"; exit 1; }
save=$(find $saves -iname qsave.vvv -size +0 | head -1)
[ -n "$save" ] || { echo "the game's save is not in $saves"; exit 1; }
echo "play: $(grep -o 'session done: .*' $log), $(( $(date +%s) - start )) s, $got checkpoints; $(sed 's/.*: \([0-9]* shaders.*presents\).*/\1/' <<<"$gpu"), all consistent; its save kept"
