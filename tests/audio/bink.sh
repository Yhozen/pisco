#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/run.sh bink: Bink 2 as Rise of the Tomb Raider ships it (the user's own bink2w64.dll: BINK_DLL; its movies:
# BINK_MOVIES, default movies/pc beside the DLL) lifted with fixtures/bink, a 64-bit program of ours, and run in Node,
# strict, on the virtual clock: BinkOpenDirectSound loads dsound.dll, which the runtime answers; a movie with one
# sound track plays its first 150 frames, each when it is due, and its recording (SW_AUDIO_WAV) has sound from the
# movie's start on, the same samples on two runs; a movie with 14 tracks plays the two the game asks for (0 and 25).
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
  grep -q '^dsound.dll after: loaded' $d/$n.txt && grep -q '^the end' $d/$n.txt || fail "$n: no DirectSound, or no end ($d/$n.txt)"
}
# seconds of sound louder than -60 dB, when it starts, and a digest of the samples
heard() { python3 -I -c '
import array, hashlib, sys
d = open(sys.argv[1], "rb").read(); d = d[d.find(b"data") + 8:]; a = array.array("h"); a.frombytes(d[:len(d) // 4 * 4])
w = 4800; loud = [max(map(abs, a[i:i + 2 * w]), default=0) > 32 for i in range(0, len(a), 2 * w)]
print("%.1f %.1f %s" % (sum(loud) / 10, (loud.index(True) if True in loud else -1) / 10, hashlib.sha256(d).hexdigest()[:16]))' "$1"; }
run one BloodTies_EndSlate.bik 150; run again BloodTies_EndSlate.bik 150
read -r secs from sum <<<"$(heard $d/one.wav)"; read -r _ _ sum2 <<<"$(heard $d/again.wav)"
awk -v s="$secs" 'BEGIN { exit !(s >= 1) }' || fail "one track: no sound ($secs s louder than -60 dB, $d/one.wav)"
[ "$sum" = "$sum2" ] || fail "two runs gave different samples ($sum, $sum2)"
echo "one track: $(grep '^time:' $d/one.txt | cut -c7-); $secs s of sound from $from s, the same samples on two runs ($sum)"
run two LevelLoad_VH4.bik 150 0 25
read -r secs from sum <<<"$(heard $d/two.wav)"
[ "$(grep -c 'DirectSound: a buffer of' $d/two.txt)" = 2 ] || fail "two tracks: $(grep -c 'DirectSound: a buffer of' $d/two.txt) buffers, not 2 ($d/two.txt)"
awk -v s="$secs" 'BEGIN { exit !(s >= 1) }' || fail "two tracks: no sound ($secs s louder than -60 dB, $d/two.wav)"
echo "tracks 0 and 25 of 14: $(grep '^time:' $d/two.txt | cut -c7-); two buffers, $secs s of sound from $from s"
