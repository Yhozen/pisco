#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/gfx/prey.sh <prey | prey-demo>: Prey (Windows x86, id Tech 4: OpenGL with ARB vertex and fragment programs) from
# the user's copy in Node, strict, on the virtual clock:
#   prey       the retail game with the 1.4 update (docs/prey.md), from its installed folder PREY_DIR (default
#              ~/games/Prey): the `start` session, to the game key dialog over the menu; no key
#   prey-demo  the demo (docs/prey-demo.md), from its download PREY_DEMO (default ~/games/prey_demo.exe): the `menu`
#              session, from the start to the main menu, no input
# Builds out/img-<app> (the first build compiles 8 files of lifted C: half an hour and more on 4 cores). Passes when the
# session ends with exit code 0, the engine's console (sent to the debugger: win_outputDebugString) says it took the ARB2
# path with buffer objects and ended its initialisation, the frames after the session's checkpoint have at least 70 draws
# each (the menu: 83 in the demo, 102 in the game), and the null back end finds every record consistent. How many frames
# there are is not checked: it varies from run to run on the virtual clock (docs/prey-demo.md, PY1). Not checked either:
# what the picture shows (the key dialog, the menu), and the console log against Wine's.
set -uo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd); cd "$root"
case ${1:-} in
  prey) input=game=${PREY_DIR:-$HOME/games/Prey}; session=start ;;
  prey-demo) input=installer=${PREY_DEMO:-$HOME/games/prey_demo.exe}; session=menu ;;
  *) echo "usage: tests/gfx/prey.sh <prey | prey-demo>"; exit 2 ;;
esac
app=$1; img=out/img-$app; log=out/$app.$session.log; saves=out/$app-saves-$session
target/release/pisco build recipes/$app --input "$input" --out $img > out/$app.build.log 2>&1 || { echo "the build failed:"; tail -3 out/$app.build.log; exit 1; }
rm -rf $saves; start=$(date +%s)
SW_STRICT=1 SW_CLOCK=16667 timeout 1200 target/release/pisco run $img --session recipes/$app/sessions/$session.json --saves $saves -- +set r_fullscreen 0 +set r_mode 3 +set win_outputDebugString 1 > $log 2>&1; code=$?
[ $code = 0 ] || { echo "the $session session ended with exit code $code:"; grep -v '^pisco: debug: *$' $log | tail -4 | cut -c1-300; exit 1; }
for said in 'using ARB_vertex_buffer_object memory' 'using ARB2 renderSystem' '--- Common Initialization Complete ---'; do
  grep -q -F -- "pisco: debug: $said" $log || { echo "the engine's console does not say \"$said\" ($log)"; exit 1; }
done
gpu=$(grep '^pisco: gpu (null back end)' $log)
grep -q ' 0 of the records were inconsistent' <<<"$gpu" || { echo "the null back end found records it could not use: $gpu"; exit 1; }
# (the checkpoint's frames and draws are counted from the start: the frames of the engine's loading are among them)
read -r frame before < <(sed -n 's/^pisco: checkpoint .* frame \([0-9]*\): \([0-9]*\) draws.*/\1 \2/p' $log)
[ -n "${before:-}" ] || { echo "the session did not reach its checkpoint ($log)"; exit 1; }
frames=$(( $(sed -n 's/.*session done: .* \([0-9]*\) frames.*/\1/p' $log) - frame )); draws=$(( $(sed 's/.* \([0-9]*\) draws .*/\1/' <<<"$gpu") - before ))
[ $frames -ge 1 ] || { echo "no frame after the checkpoint ($log)"; exit 1; }
[ $((draws / frames)) -ge 70 ] || { echo "$draws draws in the $frames frames after the checkpoint: the menu is not drawn ($log)"; exit 1; }
echo "$session: $(grep -o 'session done: .*' $log), $(( $(date +%s) - start )) s; $(sed 's/.*: \([0-9]* shaders.*presents\).*/\1/' <<<"$gpu"), $((draws / frames)) draws in each of the $frames frames after the checkpoint, all consistent"
