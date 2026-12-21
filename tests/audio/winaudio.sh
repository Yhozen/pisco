#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/run.sh winaudio: fixtures/winaudio (winmm's wave output, DirectSound 8, msacm32 and COM's sound classes, as a
# 32-bit Windows program drives them) built with llvm-mingw, lifted and run in Node in strict mode:
#   - on the virtual clock (SW_CLOCK), what it prints is fixtures/winaudio/expected.txt, its "time:" lines included,
#     and the tones of its recording (SW_AUDIO_WAV, read by tests/audio/tones.py: when each starts and ends, its
#     frequency and level, the largest jump in it) fixtures/winaudio/tones.txt; a second run gives the same samples;
#   - on the host's clock, the same lines but the "time:" ones;
#   - built for 64 bits (base/windows-x64, whose DirectSound is the same source), on the virtual clock: the same lines
#     up to COM's classes, which that build leaves out with msacm32, and the same tones.
# The expected lines are our runtime's: they have not been compared with Wine yet (the machine they were made on had
# none). Where Windows XP and Wine are known to answer otherwise, ours is a system without a capture device, without
# Core Audio (CoCreateInstance of CLSID_MMDeviceEnumerator: REGDB_E_CLASSNOTREG) and without ACM codecs (IMA ADPCM:
# ACMERR_NOTPOSSIBLE): those lines will differ under the oracle.
set -uo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd); cd "$root"
d=out/winaudio; mkdir -p $d
fail() { echo "$*"; exit 1; }
fixtures/winaudio/build.sh $d > $d/build.log 2>&1 || fail "fixtures/winaudio did not compile ($d/build.log)"
BASE=windows-x86 tools/build-app.sh $d/winaudio.exe $d/wasm > $d/lift.log 2>&1 || fail "fixtures/winaudio did not build ($d/lift.log)"
run() { SW_STRICT=1 timeout 120 node web/run-node.mjs $d/wasm/app.wasm $d/winaudio.exe; }
samples() { python3 -I -c 'import hashlib, sys; d = open(sys.argv[1], "rb").read(); print(hashlib.sha256(d[d.find(b"data") + 8:]).hexdigest()[:16])' "$1"; }
for i in 1 2; do
  SW_CLOCK=16667 SW_AUDIO_WAV=$d/sound$i.wav run > $d/got$i.txt 2>&1 || fail "the virtual clock (run $i): exit $? ($d/got$i.txt)"
  cmp -s $d/got$i.txt fixtures/winaudio/expected.txt || { echo "the virtual clock (run $i): the lines differ (< ours, > expected):"; diff $d/got$i.txt fixtures/winaudio/expected.txt | head -12; exit 1; }
  python3 -I tests/audio/tones.py $d/sound$i.wav > $d/tones$i.txt
  cmp -s $d/tones$i.txt fixtures/winaudio/tones.txt || { echo "the virtual clock (run $i): the tones differ (< ours, > expected):"; diff $d/tones$i.txt fixtures/winaudio/tones.txt | head -12; exit 1; }
done
s1=$(samples $d/sound1.wav); s2=$(samples $d/sound2.wav)
[ "$s1" = "$s2" ] || fail "two runs on the virtual clock gave different samples ($s1, $s2)"
echo "virtual clock: $(wc -l < fixtures/winaudio/expected.txt | tr -d ' ') lines; $(wc -l < fixtures/winaudio/tones.txt | tr -d ' ') tones, the same samples on two runs ($s1)"
run > $d/got-host.txt 2>&1 || fail "the host's clock: exit $? ($d/got-host.txt)"
diff <(grep -v '^time:' $d/got-host.txt) <(grep -v '^time:' fixtures/winaudio/expected.txt) > $d/host.diff || { echo "the host's clock: the lines differ (< ours, > expected):"; head -12 $d/host.diff; exit 1; }
echo "host's clock: the same lines but the times ($(grep '^time: the end' $d/got-host.txt))"
BASE=windows-x64 tools/build-app.sh $d/winaudio64.exe $d/wasm64 > $d/lift64.log 2>&1 || fail "fixtures/winaudio did not build for 64 bits ($d/lift64.log)"
SW_STRICT=1 SW_CLOCK=16667 SW_AUDIO_WAV=$d/sound64.wav timeout 120 node web/run-node.mjs $d/wasm64/app.wasm $d/winaudio64.exe > $d/got64.txt 2>&1 || fail "64 bits: exit $? ($d/got64.txt)"
grep -v '^CoCreateInstance\|^Initialize\|^acm' fixtures/winaudio/expected.txt > $d/expected64.txt
diff $d/got64.txt $d/expected64.txt > $d/64.diff || { echo "64 bits: the lines differ (< ours, > the 32-bit program's):"; head -12 $d/64.diff; exit 1; }
python3 -I tests/audio/tones.py $d/sound64.wav > $d/tones64.txt
diff $d/tones64.txt fixtures/winaudio/tones.txt > $d/64.diff || { echo "64 bits: the tones differ (< ours, > the 32-bit program's):"; head -12 $d/64.diff; exit 1; }
echo "64 bits: $(wc -l < $d/expected64.txt | tr -d ' ') lines and the tones as the 32-bit program's"
