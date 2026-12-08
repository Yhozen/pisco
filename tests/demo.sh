#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/run.sh demo: the demo image (recipes/linux-demo, docs/linux.md), when it is built into out/images/linux-demo.
# Its /init draws 12 frames of a fresh garden (sprout_frames=12 on the kernel's command line) on the virtual clock (the
# console a pipe), and the machine ends. The first and the last frame, drawn as text (fixtures/linux-sprout/screen.mjs,
# the time since boot left out), must be fixtures/linux-sprout/expected.txt (DEMO_RECORD=1 records it again).
set -uo pipefail
root=$(cd "$(dirname "$0")/.." && pwd); cd "$root"
img=${IMG:-out/images/linux-demo}; d=out/demo; mkdir -p $d
exp=fixtures/linux-sprout/expected.txt
cmd=$(sed -n 's/^cmdline = "\(.*\)"$/\1/p' recipes/linux-demo/recipe.toml)
SW_CMDLINE="$cmd sprout_frames=12" timeout 300 node web/run-node.mjs $img < /dev/null > $d/run.txt 2> $d/run.err || { echo "the demo image did not end at the exit port ($d/run.txt, $d/run.err)"; tail -3 $d/run.err; exit 1; }
node fixtures/linux-sprout/screen.mjs < $d/run.txt > $d/screen.txt || { cat $d/screen.txt; exit 1; }
[ "${DEMO_RECORD:-}" = 1 ] && cp $d/screen.txt $exp
cmp -s $d/screen.txt $exp || { echo "sprout drew otherwise (< now, > expected):"; diff $d/screen.txt $exp | head -10; exit 1; }
echo "sprout: $(head -1 $d/screen.txt), the first and the last as $exp; $(grep -ao 'sprout: [0-9]* frames, [0-9]* bytes written ([0-9]* a frame)' $d/run.txt | sed 's/^sprout: //')"
