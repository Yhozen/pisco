#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/run.sh bink: Bink 2 as Rise of the Tomb Raider ships it (the user's own bink2w64.dll: BINK_DLL; its movies:
# BINK_MOVIES, default movies/pc beside the DLL) lifted with fixtures/bink, a 64-bit program of ours, and run in Node,
# strict, on the virtual clock: BinkOpenDirectSound loads dsound.dll, which the runtime answers; a movie with one
# sound track plays its first 150 frames, each when it is due, and its recording (SW_AUDIO_WAV) holds the same samples
# on two runs (Bink's own thread fills the buffer, so the start may move by a few frames); a movie with 14 tracks plays
# the two the game asks for (0 and 25).
set -uo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd); cd "$root"
d=out/bink; mkdir -p $d
fail() { echo "$*"; exit 1; }
dll=${BINK_DLL:?BINK_DLL: bink2w64.dll of the game}; movies=${BINK_MOVIES:-$(dirname "$dll")/movies/pc}
fixtures/bink/build.sh $d "$dll" > $d/build.log 2>&1 || fail "fixtures/bink did not compile ($d/build.log)"
BASE=windows-x64 tools/build-app.sh $d/bink.exe $d/wasm > $d/lift.log 2>&1 || fail "fixtures/bink did not build ($d/lift.log)"
ln -sfn "$(cd "$movies" && pwd)" $d/movies
run() { # name of the run, movie, frames, tracks
  local n=$1; shift
  SW_STRICT=1 SW_TRACE=1 SW_CLOCK=16667 SW_AUDIO_WAV=$d/$n.wav timeout 600 node web/run-node.mjs $d/wasm/app.wasm $d/bink.exe "movies/$1" "${@:2}" > $d/$n.txt 2>&1 || fail "$n: exit $? ($d/$n.txt: $(tail -1 $d/$n.txt))"
  grep -q 'LoadLibrary DSOUND.DLL -> 0x[1-9a-f]' $d/$n.txt && grep -q '^BinkSetSoundSystem: 1' $d/$n.txt && grep -q '^the end' $d/$n.txt || fail "$n: Bink did not take DirectSound, or no end ($d/$n.txt)"
}
# the recording (32-bit float, stereo, 48 kHz): seconds of sound louder than -60 dB, when the first sample that is not
# zero comes, a digest of the 3 seconds from it on, and the longest silence after it in ms
heard() { python3 -I -c '
import array, hashlib, sys
d = open(sys.argv[1], "rb").read(); d = d[d.find(b"data") + 8:]; a = array.array("f"); a.frombytes(d[:len(d) // 8 * 8])
loud = sum(max(map(abs, a[i:i + 9600]), default=0) > 0.001 for i in range(0, len(a), 9600)) / 10
at = next((i for i in range(0, len(a), 2) if a[i] or a[i + 1]), None)
if at is None: print("0 0 none 0"); sys.exit()
gap = n = 0
for i in range(at, len(a), 2):
    n = 0 if a[i] or a[i + 1] else n + 1; gap = max(gap, n)
print("%.1f %.2f %s %d" % (loud, at / 96000, hashlib.sha256(a[at:at + 3 * 96000].tobytes()).hexdigest()[:16], gap / 48))' "$1"; }
run one BloodTies_EndSlate.bik 150; run again BloodTies_EndSlate.bik 150
read -r secs from sum gap <<<"$(heard $d/one.wav)"; read -r _ from2 sum2 _ <<<"$(heard $d/again.wav)"
awk -v s="$secs" 'BEGIN { exit !(s >= 1) }' || fail "one track: no sound ($secs s louder than -60 dB, $d/one.wav)"
[ "$sum" = "$sum2" ] || fail "two runs gave different samples ($sum, $sum2)"
awk -v a="$from" -v b="$from2" 'BEGIN { d = a - b; exit !(d < 0.1 && d > -0.1) }' || fail "two runs: the sound starts at $from s and at $from2 s"
echo "one track: $(grep '^time:' $d/one.txt | cut -c7-); $secs s of sound, from $from s and $from2 s on, the same samples on two runs ($sum), no silence in it above $gap ms"
run two LevelLoad_VH4.bik 150 0 25
read -r secs from sum gap <<<"$(heard $d/two.wav)"
[ "$(grep -c 'DirectSound: a buffer of' $d/two.txt)" = 2 ] || fail "two tracks: $(grep -c 'DirectSound: a buffer of' $d/two.txt) buffers, not 2 ($d/two.txt)"
awk -v s="$secs" 'BEGIN { exit !(s >= 1) }' || fail "two tracks: no sound ($secs s louder than -60 dB, $d/two.wav)"
echo "tracks 0 and 25 of 14: $(grep '^time:' $d/two.txt | cut -c7-); two buffers, $secs s of sound from $from s"
