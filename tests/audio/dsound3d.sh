#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/run.sh dsound3d: fixtures/dsound3d (DirectSound's 3D buffers and listener, as a 32-bit Windows program drives
# them) built with llvm-mingw, lifted and run in Node in strict mode:
#   - on the virtual clock (SW_CLOCK), what it prints is fixtures/dsound3d/expected.txt, and the tones of its
#     recording (SW_AUDIO_WAV, read by tests/audio/tones.py: each scene's frequency and the levels of the two
#     speakers; a silent scene has no line) are fixtures/dsound3d/tones.txt; every sample of the recording is a
#     number; a second run gives the same samples;
#   - on the host's clock, the same lines, but for those that say a busy machine's mixer was late ("(late: 20 ms
#     more)", at most a second); on the virtual clock such a line fails.
# The expected lines and levels are our runtime's, each from the documentation its part of the fixture names. They
# have not been compared with Wine yet (the machine they were made on had none), and Wine's dsound.dll is known to
# answer some of them otherwise (the fixture's header).
set -uo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd); cd "$root"
d=out/dsound3d; mkdir -p $d
fail() { echo "$*"; exit 1; }
fixtures/dsound3d/build.sh $d > $d/build.log 2>&1 || fail "fixtures/dsound3d did not compile ($d/build.log)"
BASE=windows-x86 tools/build-app.sh $d/dsound3d.exe $d/wasm > $d/lift.log 2>&1 || fail "fixtures/dsound3d did not build ($d/lift.log)"
run() { SW_STRICT=1 timeout 120 node web/run-node.mjs $d/wasm/app.wasm $d/dsound3d.exe; }
# the recording's samples (32-bit floats): how many are no numbers, then a hash of them all
samples() { python3 -I -c '
import array, hashlib, math, sys
d = open(sys.argv[1], "rb").read(); d = d[d.find(b"data") + 8:]; a = array.array("f"); a.frombytes(d[:len(d) // 4 * 4])
print(sum(1 for v in a if not math.isfinite(v)), hashlib.sha256(d).hexdigest()[:16])' "$1"; }
last=
for i in 1 2; do
  SW_CLOCK=16667 SW_AUDIO_WAV=$d/sound$i.wav run > $d/got$i.txt 2>&1 || fail "the virtual clock (run $i): exit $? ($d/got$i.txt)"
  cmp -s $d/got$i.txt fixtures/dsound3d/expected.txt || { echo "the virtual clock (run $i): the lines differ (< ours, > expected):"; diff $d/got$i.txt fixtures/dsound3d/expected.txt | head -12; exit 1; }
  s=$(samples $d/sound$i.wav) || fail "the virtual clock (run $i): the recording was not read ($d/sound$i.wav)"
  [ "${s%% *}" = 0 ] || fail "the virtual clock (run $i): ${s%% *} samples of the recording are no numbers ($d/sound$i.wav)"
  python3 -I tests/audio/tones.py $d/sound$i.wav > $d/tones$i.txt
  cmp -s $d/tones$i.txt fixtures/dsound3d/tones.txt || { echo "the virtual clock (run $i): the tones differ (< ours, > expected):"; diff $d/tones$i.txt fixtures/dsound3d/tones.txt | head -12; exit 1; }
  [ -z "$last" ] || [ "${s##* }" = "$last" ] || fail "two runs on the virtual clock gave different samples ($last, ${s##* })"
  last=${s##* }
done
echo "virtual clock: $(wc -l < fixtures/dsound3d/expected.txt | tr -d ' ') lines; $(wc -l < fixtures/dsound3d/tones.txt | tr -d ' ') tones, every sample a number, the same samples on two runs ($last)"
run > $d/got-host.txt 2>&1 || fail "the host's clock: exit $? ($d/got-host.txt)"
grep -v '^(late: ' $d/got-host.txt | diff - fixtures/dsound3d/expected.txt > $d/host.diff || { echo "the host's clock: the lines differ (< ours, > expected):"; head -12 $d/host.diff; exit 1; }
late=$(grep -c '^(late: ' $d/got-host.txt)
echo "host's clock: the same lines$([ "$late" = 0 ] || echo ", $late times late")"
