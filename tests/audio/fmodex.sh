#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/run.sh fmodex: FMOD Ex 4.44 as BioShock Remastered ships it (the user's own fmodex.dll: FMODEX_DLL; its sound
# banks: FMODEX_BANKS, default the game's ContentBaked/pc/Sounds_Windows) lifted with fixtures/fmodex, a program of
# ours, and run in Node, strict, on the virtual clock (SW_CLOCK), once with each output FMOD has:
#   - nosound, wavwriter (FMOD's own WAV file), dsound, winmm and auto (FMOD picks DirectSound, as on Windows XP):
#     FMOD opens, every call succeeds, the bank's subsound plays a second, nothing plays at the end, and the three
#     threads FMOD starts end when it closes (the runtime's trace, which counts the program's thread too);
#   - wasapi: FMOD finds no Core Audio (CoCreateInstance of the device enumerator: not registered) and says so with
#     its error 12, as on Windows XP;
#   - through DirectSound and WinMM, the recording (SW_AUDIO_WAV): the 2D sine at 440 Hz on both channels at -18.1 dB
#     (half scale at volume 0.5, panned to the middle), the 3D one on the right only at -29.0 dB (10 m away), neither
#     with a jump above -50 dB (tests/audio/tones.py), and the 2D sine, the bank's sound and the sine through the
#     reverb the same samples as FMOD's own WAV file (tests/audio/fmodex-compare.py), with the reverb's tail after;
#   - a second run through DirectSound gives the same samples.
# Each run prints how far behind the program's clock its sound is (the 2D sine's first sample against the 100 ms at
# which the program plays it; the recording starts with the device).
set -uo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd); cd "$root"
d=out/fmodex; mkdir -p $d
fail() { echo "$*"; exit 1; }
dll=${FMODEX_DLL:?FMODEX_DLL: fmodex.dll of the game}
banks=${FMODEX_BANKS:-$(dirname "$dll")/../../ContentBaked/pc/Sounds_Windows}; bank=streams_0_music_gui_audio.fsb
[ -f "$banks/$bank" ] || fail "no $bank in FMODEX_BANKS=$banks"
fixtures/fmodex/build.sh $d "$dll" > $d/build.log 2>&1 || fail "fixtures/fmodex did not compile ($d/build.log)"
BASE=windows-x86 tools/build-app.sh $d/fmodex.exe $d/wasm > $d/lift.log 2>&1 || fail "fixtures/fmodex did not build ($d/lift.log)"
ln -sfn "$(cd "$banks" && pwd)" $d/Sounds   # the banks in the program's folder
left=$(sed -n 's/^not lifted, each stops the app if reached: \([0-9]*\) instructions.*/\1/p' $d/lift.log)
echo "lifted: ${left:-?} instructions not lifted (3DNow!'s, which the virtual CPU does not report, and stores of a segment register on the /GS check's failure path)"
samples() { python3 -I -c 'import hashlib, sys; d = open(sys.argv[1], "rb").read(); print(hashlib.sha256(d[d.find(b"data") + 8:]).hexdigest()[:16])' "$1"; }
run() { # output, name of the run
  rm -rf $d/saves-$2; mkdir -p $d/saves-$2
  SW_STRICT=1 SW_TRACE=1 SW_CLOCK=16667 SW_SAVES=$d/saves-$2 SW_AUDIO_WAV=$d/$2.wav timeout 300 node web/run-node.mjs $d/wasm/app.wasm $d/fmodex.exe $1 Sounds/$bank 0 > $d/$2.txt 2>&1
}
number() { case $1 in nosound) echo 2 ;; wavwriter) echo 3 ;; dsound|auto) echo 6 ;; winmm) echo 7 ;; esac; }   # FMOD_OUTPUTTYPE
for o in nosound wavwriter dsound winmm auto; do
  run $o $o || fail "$o: exit $? ($d/$o.txt)"
  t=$d/$o.txt
  bad=$(grep -E '^[A-Z][A-Za-z_0-9 (),]*: -?[0-9]+$' $t | grep -v ': 0$' | head -3 | tr '\n' ' ')   # a call's line: its name, what FMOD answered
  [ -z "$bad" ] || fail "$o: FMOD refused $bad($t)"
  grep -q "^output: $(number $o)$" $t || fail "$o: FMOD's output is not $(number $o) ($(grep '^output' $t))"
  played=$(sed -n 's/^at [0-9]* ms: played \([0-9]*\) ms of it.*/\1/p' $t)
  [ "${played:-0}" -ge 900 ] && [ "$played" -le 1100 ] || fail "$o: the bank's subsound played ${played:-no} ms in a second"
  grep -q '^channels playing: 0$' $t && grep -q 'the end$' $t || fail "$o: FMOD did not stop and close ($t)"
  starts=$(grep -c 'pisco: thread [0-9]* starts' $t); ends=$(grep -c 'pisco: thread [0-9]* ends' $t)
  [ "$starts" = 4 ] && [ "$ends" = 4 ] || fail "$o: the threads (the program's and FMOD's 3): $starts started, $ends ended"
  echo "$o: output $(number $o), the bank played $played ms, FMOD's 3 threads started and ended, $(grep 'the end$' $t | sed 's/^at \([0-9]*\) ms.*/the end at \1 ms/')"
done
fmod=$d/saves-wavwriter/@game/fmodoutput.wav
[ -f $fmod ] || fail "FMOD's WAV writer wrote no file ($d/saves-wavwriter)"
for o in dsound winmm; do
  python3 -I tests/audio/tones.py $d/$o.wav > $d/$o-tones.txt
  read -r a z hz l r step <<<"$(sed -n '1s/^\([0-9.]*\) \([0-9.]*\) s: \([0-9]*\) Hz, left \([-0-9.]*\) dB, right \([-0-9.]*\) dB, worst step \([-0-9]*\) dB$/\1 \2 \3 \4 \5 \6/p' $d/$o-tones.txt)"
  [ "$hz" = 440 ] && [ "$l" = -18.1 ] && [ "$r" = -18.1 ] && [ "$step" -lt -50 ] || fail "$o: the 2D sine is not there: $(head -1 $d/$o-tones.txt)"
  read -r _ _ hz3 l3 r3 step3 <<<"$(sed -n '2s/^\([0-9.]*\) \([0-9.]*\) s: \([0-9]*\) Hz, left \([-0-9.]*\) dB, right \([-0-9.]*\) dB, worst step \([-0-9]*\) dB$/\1 \2 \3 \4 \5 \6/p' $d/$o-tones.txt)"
  [ "$hz3" = 440 ] && [ "$l3" = -180.0 ] && [ "$r3" = -29.0 ] && [ "$step3" -lt -50 ] || fail "$o: the 3D sine is not there: $(sed -n 2p $d/$o-tones.txt)"
  python3 -I tests/audio/fmodex-compare.py $d/$o.wav $fmod > $d/$o-compare.txt || fail "$o: $(cat $d/$o-compare.txt)"
  [ "$(grep -c 'largest difference -180 dB' $d/$o-compare.txt)" = 3 ] || fail "$o: not FMOD's own samples: $(grep -v 'difference -180' $d/$o-compare.txt | head -2)"
  read -r early late <<<"$(sed -n "s/^the reverb's tail: \([-0-9.]*\) dB, then \([-0-9.]*\) dB$/\1 \2/p" $d/$o-compare.txt)"
  awk -v e="$early" -v l="$late" 'BEGIN { exit !(l > -60 && e > l + 3) }' || fail "$o: no reverb tail ($early dB, then $late dB)"
  first=$(sed -n "1s/^the 2D sine: at \([0-9.]*\) s in ours.*/\1/p" $d/$o-compare.txt)
  echo "$o: the 2D sine ${a}-${z} s (440 Hz, -18.1 dB, worst step $step dB), the 3D one on the right at -29.0 dB, the bank and the reverb FMOD's own samples, the reverb's tail $early then $late dB; $(awk -v f="$first" 'BEGIN { printf "%d", f * 1000 - 100 }') ms behind the program's clock"
done
run dsound dsound2 || fail "dsound, again: exit $?"
s1=$(samples $d/dsound.wav); s2=$(samples $d/dsound2.wav)
[ "$s1" = "$s2" ] || fail "two runs through DirectSound gave different samples ($s1, $s2)"
echo "dsound, again: the same samples ($s1)"
run wasapi wasapi; code=$?
[ $code = 1 ] && grep -q '^GetNumDrivers: 12$' $d/wasapi.txt && grep -q 'CoCreateInstance of a class not registered here ({bcde0395' $d/wasapi.txt || fail "wasapi: not refused as on Windows XP (exit $code, $d/wasapi.txt)"
echo "wasapi: no Core Audio (CLSID_MMDeviceEnumerator not registered): FMOD's error 12, as on Windows XP"
