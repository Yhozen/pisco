// SPDX-License-Identifier: GPL-2.0-or-later
// node fixtures/linux-sprout/screen.mjs < console: what sprout drew, as text. Its output is drawn on a grid as a
// terminal would (cursor moves, clearing; colours dropped), and the screen is printed after the first frame and
// after the last (each frame ends by parking the cursor below the garden, at row 18), its time since boot as `up --:--:--`.
import fs from 'node:fs';
const s = fs.readFileSync(0, 'latin1'), start = s.indexOf('\x1b[H\x1b[2J');
if (start < 0) { console.log('sprout drew nothing'); process.exit(1); }
let grid = [], row = 0, col = 0; const shots = [];
const show = () => Array.from(grid, (l) => Array.from(l || [], (c) => c || ' ').join('').trimEnd()).join('\n').replace(/up \d\d:\d\d:\d\d/, 'up --:--:--').trimEnd();
for (let i = start; i < s.length;) {
  const m = /^\x1b\[([0-9;?]*)([A-Za-z])/.exec(s.slice(i, i + 16));
  if (m) {
    const n = m[1].split(';').map(Number);
    if (m[2] === 'H') { row = (n[0] || 1) - 1; col = (n[1] || 1) - 1; if (row === 17 && col === 0) shots.push(show()); }
    else if (m[2] === 'J' && m[1] === '2') grid = [];
    i += m[0].length; continue;
  }
  const ch = s[i++];
  if (ch === '\r' || ch === '\n') { if (ch === '\n') break; continue; }   // (sprout's last words, after it cleared the screen)
  (grid[row] ||= [])[col++] = ch;
}
console.log(`${shots.length} frames drawn\n-- the first\n${shots[0]}\n-- the last\n${shots[shots.length - 1]}`);
