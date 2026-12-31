#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/run.sh xaudio27: fixtures/xaudio27 (XAudio2 2.7 as a 32-bit Windows program drives it: PCM, ADPCM, a loop, a
# stream fed from OnBufferEnd, a submix voice; ADPCM cut inside a block) built with llvm-mingw, lifted and run in Node in strict mode, twice on the
# virtual clock and once on the host's, at the same time. What it prints must be fixtures/xaudio27/expected.txt on both
# clocks; on the virtual clock its tones (SW_AUDIO_WAV, read by tests/audio/tones.py) are fixtures/xaudio27/tones.txt and
# the two runs give the same samples. The expected lines are our runtime's: they have not been compared with Wine yet.
set -uo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd); cd "$root"
d=out/xaudio27; mkdir -p $d
fail() { echo "$*"; exit 1; }
fixtures/xaudio27/build.sh $d > $d/build.log 2>&1 || fail "fixtures/xaudio27 did not compile ($d/build.log)"
BASE=windows-x86 tools/build-app.sh $d/xaudio27.exe $d/wasm > $d/lift.log 2>&1 || fail "fixtures/xaudio27 did not build ($d/lift.log)"
run() { local n=$1; shift; env "$@" SW_STRICT=1 SW_AUDIO_WAV=$d/$n.wav timeout 60 node web/run-node.mjs $d/wasm/app.wasm $d/xaudio27.exe > $d/$n.txt 2> $d/$n.err; }
run virtual1 SW_CLOCK=16667 & a=$!; run virtual2 SW_CLOCK=16667 & b=$!; run host SW_PACE= & h=$!
wait $a || fail "the virtual clock (run 1): exit $? ($d/virtual1.err)"
wait $b || fail "the virtual clock (run 2): exit $? ($d/virtual2.err)"
wait $h || fail "the host's clock: exit $? ($d/host.err)"
for n in virtual1 virtual2 host; do tr -d '\r' < $d/$n.txt | grep -v '^pisco:' | diff - fixtures/xaudio27/expected.txt > $d/$n.diff || { echo "$n: the lines differ (< ours, > expected):"; head -12 $d/$n.diff; exit 1; }; done
python3 -I tests/audio/tones.py $d/virtual1.wav | diff - fixtures/xaudio27/tones.txt > $d/tones.diff || { echo "the tones differ (< ours, > expected):"; head -12 $d/tones.diff; exit 1; }
cmp -s $d/virtual1.wav $d/virtual2.wav || fail "two runs on the virtual clock gave different samples"
echo "$(wc -l < fixtures/xaudio27/expected.txt | tr -d ' ') lines on both clocks; $(wc -l < fixtures/xaudio27/tones.txt | tr -d ' ') tones; the same samples on two runs"
