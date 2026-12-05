#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
#
# The native oracle: runs an app in the image's root on this machine, drives it through the host backend's input
# file, and keeps the frames that show each step under OUT (default <repo>/out/android/oracle).
#   oracle.sh test                              the test app (out/android/test-app.apk), its own session
#   oracle.sh APK [SCRIPT] [RUN_MS]             an app installed by root-overlay.sh, as its path in the root
#                                               (/data/app/<package>/base.apk); SCRIPT drives it (below), RUN_MS
#                                               ends the run (default 60000)
#   ORACLE_VM=-Xint oracle.sh ...               VM options for the runs (the launcher's default is -Xusejit:false)
# A script is one step a line: `wait SECONDS X,Y TEST` polls until the shell test holds, with $px the pixel at X,Y
# (r,g,b,a) and $r its red; `sleep SECONDS`; `keep NAME` copies the latest frame to OUT/NAME.png; `#` a comment;
# any other line is an input line as the host reads it (`tap X Y`, `key CODE`, `key down|up CODE`, `text ...`).
# Needs sudo and a root prepared by root-overlay.sh. Starts the dnsproxyd stand-in if it is not running. Times are
# wall clock from the launch.
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
REPO=$(cd "$HERE/.." && pwd)
R=${ROOT:-$HOME/android-x86_64/root}
OUT=${OUT:-$REPO/out/android/oracle}
H=$R/data/pisco/host
mkdir -p "$OUT"
what=${1:?usage: oracle.sh test | oracle.sh APK [SCRIPT] [RUN_MS]}

[ -S "$R/dev/socket/logdw" ] ||
  { echo "no logd stand-in on $R/dev/socket/logdw: Android's log lines are dropped" >&2; }
if ! pgrep -f "dnsproxyd.py $R" >/dev/null; then
  sudo nohup python3 -I "$HERE/dnsproxyd.py" "$R/dev/socket/dnsproxyd" "$OUT/dnsproxyd.log" >/dev/null 2>&1 &
  sleep 1
fi

ms() { echo $(( $(date +%s%N) / 1000000 )); }
input() { printf '%s\n' "$@" | sudo tee -a "$H/input" >/dev/null; }
pixel() { python3 -I "$HERE/pngpixel.py" "$H/latest.png" "$1" 2>/dev/null || echo 0,0,0,0; }
# wait_px SECONDS X,Y TEST: polls until the shell test (run with $px set to the pixel at X,Y, $r to its red) holds.
wait_px() {
  t=0
  while [ $t -lt $(( $1 * 10 )) ]; do
    px=$(pixel "$2"); r=${px%%,*}
    if eval "$3"; then return 0; fi
    sleep 0.1
    t=$((t + 1))
  done
  echo "timed out waiting at $2 (last $px)" >&2
  return 1
}
first_frame() {
  start=$1
  while [ ! -e "$H/frames/00000.png" ]; do sleep 0.02; done
  echo "first frame after $(( $(ms) - start )) ms (wall, from launch)"
}
launch() {
  sudo truncate -s0 "$H/input"
  sudo rm -f "$H/frames/"*.png "$H/latest.png"
  start=$(ms)
  # shellcheck disable=SC2086
  PISCO_RUN_MS=$2 sh "$HERE/run.sh" ${ORACLE_VM:-} "$1" > "$OUT/$3.log" 2>&1 &
  first_frame "$start"
}
keep() { cp "$H/latest.png" "$OUT/$1.png"; echo "  $OUT/$1.png"; }
# script FILE: the steps of a session, one a line (see the header)
script() {
  while IFS= read -r line; do
    case $line in
      ''|'#'*) ;;
      'wait '*) set -- $line; w=$2; xy=$3; shift 3; wait_px "$w" "$xy" "$*"; echo "  $xy after $(( $(ms) - start )) ms" ;;
      'sleep '*) sleep "${line#sleep }" ;;
      'keep '*) keep "${line#keep }" ;;
      *) input "$line" ;;
    esac
  done < "$1"
}

if [ "$what" = test ]; then
  echo "test app:"
  launch /data/app/pisco.testapp/base.apk 15000 test-app
  # The window's light background means the activity has drawn.
  wait_px 20 480,300 '[ "$r" -gt 240 ]' && sleep 1
  keep test-app-1
  input "tap 68 172" "tap 300 125" "key down 59" "key 36" "key up 59" "key 33" "key 40" "key 40" "key 43" "text , world"
  sleep 2
  keep test-app-2
  input "tap 160 172"
  sleep 2
  keep test-app-3-dialog
  input "tap 684 321"
  sleep 2
  keep test-app-4-dismissed
  wait
else
  name=$(basename "$(dirname "$what")")
  echo "$name:"
  launch "$what" "${3:-60000}" "$name"
  if [ -n "${2:-}" ]; then script "$2"; fi
  wait
  tail -3 "$OUT/dnsproxyd.log" 2>/dev/null || true
fi
