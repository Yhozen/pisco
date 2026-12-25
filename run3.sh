#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Only on this branch: the next run of Shadow Warrior on a computer whose Steam has it. Installed first; about 11 minutes.
# Its logs and pictures are in ~/swcr-run3, and stay out of the repository.
OUT=~/swcr-run3; mkdir -p "$OUT"; APP=shadow-warrior-classic-redux
node_run() { # name, seconds, the game's arguments: in Node, strict, no picture
  n=$1 t=$2; shift 2; SW_STRICT=1 timeout "$t" target/release/pisco run $APP ${@+-- "$@"} > "$OUT/$n.txt" 2>&1; echo "exit $?" >> "$OUT/$n.txt"; }
page_run() { # name, port, seconds, keys, the game's arguments: in Chrome, with pictures
  n=$1 p=$2 t=$3 k=$4; shift 4
  target/release/pisco open $APP --no-browser --port "$p" ${@+-- "$@"} > "$OUT/$n-open.txt" 2>&1 & s=$!
  for _ in $(seq 100); do u=$(grep -o 'http://[^ ]*' "$OUT/$n-open.txt" | head -1); [ -n "$u" ] && break; sleep 0.1; done
  URL="$u" TIMEOUT="$t" KEYS="$k" SHOTS="$OUT/$n" SHOTS_AT=10,20,30,45,60,75,90,105,120,135,150,165 node tools/run-chrome.mjs > "$OUT/$n.txt" 2>&1; echo "exit $?" >> "$OUT/$n.txt"; kill $s; }

node_run node 120 & node_run node-level 120 -level1 & wait
page_run films 7491 175 '[]'
page_run menu 7492 175 '[[8000,"Escape",27,1],[8200,"Escape",27,0],[16000,"Escape",27,1],[16200,"Escape",27,0],[60000,"Enter",13,1],[60200,"Enter",13,0],[80000,"ArrowDown",40,1],[80200,"ArrowDown",40,0],[100000,"Enter",13,1],[100200,"Enter",13,0],[125000,"Enter",13,1],[125200,"Enter",13,0]]'
page_run level 7493 175 '[[90000,"ArrowUp",38,1],[96000,"ArrowUp",38,0],[110000,"ControlLeft",17,1],[111000,"ControlLeft",17,0],[125000,"ArrowRight",39,1],[127000,"ArrowRight",39,0]]' -level1
