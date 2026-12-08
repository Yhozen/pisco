#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/run.sh wasapi: fixtures/wasapi (WASAPI's shared mode, a 64-bit Windows program) built with llvm-mingw,
# lifted and run in Node in strict mode:
#   - on the virtual clock (SW_CLOCK), what it prints must be what it prints under Wine (fixtures/wasapi/expected.txt;
#     tools/oracle-wine/oracle.sh run wasapi <exe> makes it again), and its sound (SW_AUDIO_WAV) two tones of a
#     second, the same samples on a second run;
#   - on the virtual clock with --threads (each tone on a thread of its own, the main thread waiting): the same lines,
#     and a recording that several threads wrote (the mixer runs on the thread that moves the clock: the two tones'
#     threads, and the main thread when it finds the others waiting) is the same two seconds: its length, each
#     second at the tone's level, the samples of the run without threads, on two runs. Before 61fab98 each thread
#     kept its own place in the file and opened it anew; this recording then said it held 0.02 s;
#   - on the host's clock (the mixer's thread, the event signalled from it), the same lines;
#   - when the oracle's recording is there (out/oracle/wasapi/wine-audio.wav, from `oracle.sh start` and `stop`):
#     it sounds about as long and as loud as ours.
set -uo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd); cd "$root"
d=out/wasapi; mkdir -p $d
fail() { echo "$*"; exit 1; }
fixtures/wasapi/build.sh $d > $d/build.log 2>&1 || fail "fixtures/wasapi did not compile ($d/build.log)"
BASE=windows-x64 tools/build-app.sh $d/wasapi.exe $d/wasm > $d/lift.log 2>&1 || fail "fixtures/wasapi did not build ($d/lift.log)"
run() { SW_STRICT=1 timeout 120 node web/run-node.mjs $d/wasm/app.wasm $d/wasapi.exe "$@"; }
same() { # what a run printed, against Wine's
  cmp -s "$1" fixtures/wasapi/expected.txt || { echo "$2: differs from what it prints under Wine (< ours, > Wine):"; diff "$1" fixtures/wasapi/expected.txt | head -12; exit 1; }
}
SW_CLOCK=16667 SW_AUDIO_WAV=$d/sound.wav run > $d/got.txt 2>&1; same $d/got.txt "the virtual clock"
SW_CLOCK=16667 SW_AUDIO_WAV=$d/sound2.wav run > $d/got2.txt 2>&1; same $d/got2.txt "the virtual clock, again"
level() { python3 -I tools/oracle-wine/audio-compare.py "$1" | sed -n 's/.*: \([0-9.]*\) s at .*mean \([-0-9.]*\) dB, peak \([-0-9.]*\) dB; samples sha256 \([0-9a-f]*\)$/\1 \2 \3 \4/p'; }
read -r len mean peak sum <<<"$(level $d/sound.wav)"; read -r _ _ _ sum2 <<<"$(level $d/sound2.wav)"
# two tones at a quarter of full scale: -15.1 dB mean (a sine's RMS), -12.0 dB peak, for the two seconds they play
[ "$mean" = -15.1 ] && [ "$peak" = -12.0 ] && [ "$len" = 2.0 ] || fail "the sound is not the two tones: $len s, mean $mean dB, peak $peak dB"
[ "$sum" = "$sum2" ] || fail "two runs gave different sound ($sum, $sum2)"
echo "virtual clock: $(wc -l < fixtures/wasapi/expected.txt) lines equal Wine's; sound $len s, mean $mean dB, peak $peak dB, samples $sum on both runs"
# each second's RMS, rounded to a dB (tools/wav-levels.mjs); past the two tones come 480 frames near silence
seconds() { node tools/wav-levels.mjs "$1" | sed -n 's/^seconds (dB): //p'; }
for i in 1 2; do
  SW_CLOCK=16667 SW_AUDIO_WAV=$d/threads$i.wav run --threads > $d/got-threads$i.txt 2>&1; same $d/got-threads$i.txt "the virtual clock, --threads (run $i)"
  read -r tlen _ _ tsum <<<"$(level $d/threads$i.wav)"; tsec=$(seconds $d/threads$i.wav)
  [ "$tlen" = 2.0 ] && [[ "$tsec" == "-15 -15"* ]] || fail "--threads (run $i): the recording is not the two tones: $tlen s, seconds at ${tsec:-nothing} dB"
  [ "$tsum" = "$sum" ] || fail "--threads (run $i): the samples differ from the run without threads ($tsum, $sum)"
done
echo "virtual clock, --threads: the same lines; sound $tlen s, seconds at $tsec dB, samples $tsum on both runs"
run > $d/got-host.txt 2>&1; same $d/got-host.txt "the host's clock"
echo "host's clock: the same lines"
w=out/oracle/wasapi/wine-audio.wav
# how long a recording sounds (0.1 s windows above -40 dB) and how loud it is there
sounding() { python3 -I -c '
import math, struct, sys
d = open(sys.argv[1], "rb").read(); at = 12
while at + 8 <= len(d):
    cid, n = d[at:at + 4], struct.unpack("<I", d[at + 4:at + 8])[0]; body = d[at + 8:at + 8 + n]
    if cid == b"fmt ": tag, ch, rate, _, _, bits = struct.unpack("<HHIIHH", body[:16])
    if cid == b"data": break
    at += 8 + n + (n & 1)
k = len(body) // (bits // 8)
s = struct.unpack(f"<{k}f", body[:4 * k]) if bits == 32 else [v / 32768 for v in struct.unpack(f"<{k}h", body[:2 * k])]
w = rate // 10 * ch; loud = [math.sqrt(sum(v * v for v in s[i:i + w]) / w) for i in range(0, len(s) - w + 1, w)]
loud = [r for r in loud if r > 0.01]
print(f"{len(loud) / 10:.1f}", f"{20 * math.log10(math.sqrt(sum(r * r for r in loud) / len(loud))) if loud else -99:.1f}")' "$1"; }
if [ -f $w ]; then
  read -r ours_s ours_db <<<"$(sounding $d/sound.wav)"; read -r wine_s wine_db <<<"$(sounding $w)"
  # Wine plays on the wall clock and underruns when the machine is busy (gaps that stretch the tones): a loose check
  awk -v s="$wine_s" -v a="$ours_db" -v b="$wine_db" 'BEGIN { d = a - b; if (d < 0) d = -d; exit !(s >= 1.8 && s <= 3.5 && d <= 3) }' || fail "Wine's recording is not the two tones: $wine_s s at $wine_db dB (ours $ours_s s at $ours_db dB)"
  echo "Wine's recording sounds $wine_s s at $wine_db dB, ours $ours_s s at $ours_db dB"
else echo "no recording of the oracle in $w: not compared"; fi
