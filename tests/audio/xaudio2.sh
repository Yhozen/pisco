#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/run.sh xaudio2: fixtures/xaudio2 (XAudio2's callbacks, a 64-bit Windows program of our own) built with llvm-mingw,
# lifted and run in Node in strict mode on the host's clock (the callbacks run on the mixer's thread; a virtual clock has
# none): the engine's passes, a voice fed from its callback, the engine stopped and started. What it prints must be
# fixtures/xaudio2/expected.txt, and its sound (SW_AUDIO_WAV) a second of a tone without a gap.
set -uo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd); cd "$root"
if ! command -v timeout > /dev/null; then timeout() { local s=${1%s}; shift; perl -e 'alarm shift; exec @ARGV or exit 127' "$s" "$@"; }; fi
d=out/xaudio2; mkdir -p $d
fail() { echo "$*"; exit 1; }
fixtures/xaudio2/build.sh $d > $d/build.log 2>&1 || fail "fixtures/xaudio2 did not compile ($d/build.log)"
BASE=windows-x64 tools/build-app.sh $d/xaudio2.exe $d/wasm > $d/lift.log 2>&1 || fail "fixtures/xaudio2 did not build ($d/lift.log)"
SW_STRICT=1 SW_AUDIO_WAV=$d/sound.wav timeout 120 node web/run-node.mjs $d/wasm/app.wasm $d/xaudio2.exe > $d/got.txt 2> $d/err.txt || fail "it ended with $? ($d/err.txt)"
tr -d '\r' < $d/got.txt | cmp -s - fixtures/xaudio2/expected.txt || { echo "prints otherwise than fixtures/xaudio2/expected.txt (<):"; diff <(tr -d '\r' < $d/got.txt) fixtures/xaudio2/expected.txt | head -8; exit 1; }
# the tone: from the first sample that sounds to the last, a second at a quarter of full scale (-15.1 dB), no silent run
read -r len rms gap <<<"$(python3 -I -c '
import math, struct, sys
d = open(sys.argv[1], "rb").read(); at = d.index(b"data"); s = struct.unpack(f"<{(len(d) - at - 8) // 4}f", d[at + 8:at + 8 + (len(d) - at - 8) // 4 * 4])[::2]
on = [i for i, v in enumerate(s) if abs(v) > 1e-3]; s = s[on[0]:on[-1] + 1]; run = most = 0
for v in s:
    run = run + 1 if abs(v) < 1e-3 else 0; most = max(most, run)
print(f"{len(s) / 48000:.2f} {20 * math.log10(math.sqrt(sum(v * v for v in s) / len(s))):.1f} {most}")' $d/sound.wav)"
[ "$len" = 1.00 ] && [ "$rms" = -15.1 ] && [ "$gap" -lt 8 ] || fail "the sound is not the tone: $len s at $rms dB, a silence of $gap samples ($d/sound.wav)"
echo "$(wc -l < fixtures/xaudio2/expected.txt | tr -d ' ') lines as expected; the tone from the callback: $len s at $rms dB, no gap"
