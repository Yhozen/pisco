#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Only on this branch: a run of Shadow Warrior on a computer whose Steam has it. Installed first; about 5 minutes.
# Its logs, pictures and sound levels are in ~/swcr-run5, and stay out of the repository.
OUT=${OUT:-~/swcr-run5}; mkdir -p "$OUT"; APP=${APP:-shadow-warrior-classic-redux}
keys() { # "<ms> <code> <keyCode> [held ms]" a line -> the page's list of presses
  node -e 'const l=[];for(const s of require("fs").readFileSync(0,"utf8").split(/[\n;]/)){const [t,c,k,h]=s.trim().split(/ +/);if(c)l.push([+t,c,+k,1],[+t+ +(h||150),c,+k,0])}console.log(JSON.stringify(l))'; }
sound_run() { # name, the game's arguments: in Node, strict, 60 s; the sound it mixed, as levels a second
  n=$1; shift; SW_STRICT=1 SW_AUDIO_WAV="$OUT/$n.wav" timeout 60 target/release/pisco run $APP ${@+-- "$@"} > "$OUT/$n.txt" 2>&1
  echo "exit $?" >> "$OUT/$n.txt"; node tools/wav-levels.mjs "$OUT/$n.wav" >> "$OUT/$n.txt" 2>&1; }
page_run() { # name, port, seconds, the times of its pictures: in Chrome. The rest comes in the environment
  target/release/pisco open $APP --no-browser --port "$2" > "$OUT/$1-open.txt" 2>&1 & s=$!
  for _ in $(seq 100); do u=$(grep -o 'http://[^ ]*' "$OUT/$1-open.txt" | head -1); [ -n "$u" ] && break; sleep 0.1; done
  URL="$u&stats=1" TIMEOUT="$3" SHOTS="$OUT/$1" SHOTS_AT="$4" node tools/run-chrome.mjs > "$OUT/$1.txt" 2>&1; echo "exit $?" >> "$OUT/$1.txt"; kill $s; }

sound_run sound-menu & sound_run sound-level -level1 & wait

# OPTIONS, VIDEO SETTINGS: another video mode, applied and kept, then back to the main menu
KEYS=$(keys << 'K'
8000 Escape 27; 16000 Escape 27; 21000 ArrowDown 40; 21500 ArrowDown 40; 22000 ArrowDown 40; 22500 ArrowDown 40; 23500 Enter 13; 25000 ArrowDown 40; 25500 ArrowDown 40; 26500 Enter 13
29000 ArrowRight 39; 32000 Enter 13; 36000 Enter 13; 40000 Escape 27; 42000 Escape 27
K
) page_run video 7491 52 "$(seq -s, 22 2 50)"

# a level: god mode by the game's own cheat, walk, turn, throw, look with the mouse, save; the page loaded again: load, quit
KEYS=$(keys << 'K'
8000 Escape 27; 16000 Escape 27; 22000 Enter 13; 25000 Enter 13; 28000 ArrowUp 38; 31000 Enter 13
36000 KeyS 83; 36300 KeyW 87; 36600 KeyC 67; 36900 KeyH 72; 37200 KeyA 65; 37500 KeyN 78; 40000 Space 32
42000 ArrowUp 38 2000; 45000 ArrowRight 39 800; 46500 ArrowUp 38 2000; 49000 Digit2 50; 50500 ControlLeft 17 2000; 53000 KeyA 65 400
64000 Escape 27; 66000 ArrowDown 40; 68000 Enter 13; 71000 Enter 13; 75000 ArrowUp 38 3000
K
) INPUT='[[55,"Input.dispatchMouseEvent",{"type":"mousePressed","x":300,"y":200,"button":"left","clickCount":1}],[55.1,"Input.dispatchMouseEvent",{"type":"mouseReleased","x":300,"y":200,"button":"left","clickCount":1}],[55.5,"Runtime.evaluate",{"expression":"console.log(\"pointer lock: \"+!!document.pointerLockElement)"}],[56,"Input.dispatchMouseEvent",{"type":"mouseMoved","x":340,"y":200}],[56.3,"Input.dispatchMouseEvent",{"type":"mouseMoved","x":380,"y":200}],[56.6,"Input.dispatchMouseEvent",{"type":"mouseMoved","x":420,"y":200}],[56.9,"Input.dispatchMouseEvent",{"type":"mouseMoved","x":460,"y":200}],[58,"Input.dispatchMouseEvent",{"type":"mousePressed","x":460,"y":200,"button":"left","clickCount":1}],[59.5,"Input.dispatchMouseEvent",{"type":"mouseReleased","x":460,"y":200,"button":"left","clickCount":1}]]' \
RELOAD_AT=88 KEYS2=$(keys << 'K'
8000 Escape 27; 16000 Escape 27; 22000 ArrowDown 40; 24000 Enter 13; 28000 Enter 13; 31000 Enter 13
40000 Escape 27; 42000 ArrowDown 40; 42500 ArrowDown 40; 43000 ArrowDown 40; 43500 ArrowDown 40; 44000 ArrowDown 40; 44500 ArrowDown 40; 46000 Enter 13; 50000 Enter 13
56000 Escape 27; 58000 ArrowDown 40; 58500 ArrowDown 40; 59000 ArrowDown 40; 59500 ArrowDown 40; 60000 ArrowDown 40; 60500 ArrowDown 40; 62000 Enter 13; 64000 ArrowUp 38; 66000 Enter 13
K
) page_run play 7492 172 "$(seq -s, 20 3 170)"
