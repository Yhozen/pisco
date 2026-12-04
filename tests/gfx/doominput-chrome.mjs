// SPDX-License-Identifier: GPL-2.0-or-later
// tests/gfx/doominput-chrome.mjs (from tests/gfx/doominput.sh with IN_CHROME=1): Doom's controls in headless Chrome, with
// the input a person gives: DevTools key and mouse events (so the page's own listeners, web/browser/main.js, turn them
// into the app's input) and a stand-in for the first gamepad (navigator.getGamepads, before the page's scripts run).
// Each act is marked in the page's console ("mark <name>"); Doom's -probe lines (fixtures/doom/probe.h) say what the
// game did between two marks. Real time: the acts are a second or more apart, and each check asks for what a person
// would see (a shot, the player turned), not for a number of tics.
import { spawn } from 'node:child_process'; import path from 'node:path'; import fs from 'node:fs';
const root = path.resolve(path.dirname(new URL(import.meta.url).pathname), '../..'), d = path.join(root, 'out/doom');
const K = { ControlLeft: ['Control', 17, 1], ControlRight: ['Control', 17, 2], ArrowUp: ['ArrowUp', 38, 0] };
const key = (t, code, down) => { const [k, vk, location] = K[code]; return [t, 'Input.dispatchKeyEvent', { type: down ? 'rawKeyDown' : 'keyUp', code, key: k, windowsVirtualKeyCode: vk, location, modifiers: k === 'Control' && down ? 2 : 0 }]; };
const mouse = (t, type, extra = {}) => [t, 'Input.dispatchMouseEvent', { type, x: 400, y: 300, button: 'left', clickCount: 1, ...extra }];
const js = (t, expression) => [t, 'Runtime.evaluate', { expression }];
const mark = (t, name, more = '') => js(t, `console.log('mark ${name}'); ${more}`);
const acts = [
  mark(0, 'start'),
  mark(1, 'ctrl-left'), key(1, 'ControlLeft', 1), key(1.15, 'ControlLeft', 0),
  mark(3, 'ctrl-right'), key(3, 'ControlRight', 1), key(3.15, 'ControlRight', 0),
  mark(5, 'ctrl-held'), key(5, 'ControlLeft', 1), key(7.5, 'ControlLeft', 0), mark(7.5, 'ctrl-released'),
  // the first click takes the pointer (Pointer Lock) and is not the app's; the next one is
  mark(9.5, 'lock'), mouse(9.5, 'mousePressed'), mouse(9.6, 'mouseReleased'),
  mark(11, 'click'), mouse(11, 'mousePressed'), mouse(11.15, 'mouseReleased'),
  mark(12.5, 'turn'), ...Array.from({ length: 10 }, (_, i) => mouse(12.5 + i * 0.05, 'mouseMoved', { x: 420 + 30 * i, button: 'none' })),
  mark(14, 'pad-b', 'window.__pad.buttons[1] = 1'), js(14.2, 'window.__pad.buttons[1] = 0'),
  mark(16, 'pad-rt', 'window.__pad.buttons[7] = 1'), js(16.2, 'window.__pad.buttons[7] = 0'),
  mark(18, 'move-fire'), key(18, 'ArrowUp', 1), key(18, 'ControlLeft', 1), key(19, 'ArrowUp', 0), key(19, 'ControlLeft', 0),
  // keys and the mouse's button held when the page loses the focus: nothing stays down
  mark(21, 'blur'), key(21, 'ArrowUp', 1), key(21, 'ControlLeft', 1), mouse(21, 'mousePressed'), js(21.5, "window.dispatchEvent(new Event('blur'))"),
  mark(23, 'blurred'),
  mark(25, 'end', 'setTimeout(() => console.log("mark done"), 100)'),
];
const pad = `window.__pad = { buttons: new Array(17).fill(0), axes: [0, 0, 0, 0] };
navigator.getGamepads = () => [{ connected: true, id: 'stand-in', mapping: 'standard', index: 0, timestamp: performance.now(),
  buttons: window.__pad.buttons.map((v) => ({ pressed: v > 0.5, value: v })), axes: window.__pad.axes }];`;
// (its own exit ends the wait, not its output's end: a server it started may keep the output open a while longer)
const run = await new Promise((resolve) => {
  const p = spawn(process.execPath, [path.join(root, 'tools/run-chrome.mjs'), 'wasm/app.wasm', 'game/doom.exe', '-warp', '1', '1', '-skill', '3', '-probe'], {
    cwd: d, env: { ...process.env, INPUT: JSON.stringify(acts), INPUT_AFTER: '^probe \\d+ tic 70 ', INIT_SCRIPT: pad, DURATION: '120', TIMEOUT: '180' } });
  let stdout = '', stderr = '';
  p.stdout.on('data', (b) => { stdout += b; }); p.stderr.on('data', (b) => { stderr += b; });
  p.on('exit', () => setTimeout(() => { p.stdout.destroy(); p.stderr.destroy(); resolve({ stdout, stderr }); }, 500));
});
fs.mkdirSync(path.join(d, 'input'), { recursive: true }); fs.writeFileSync(path.join(d, 'input/chrome.txt'), run.stdout + run.stderr);
// per mark: shots (ammo spent), pistol sounds, attack seen, the turn, the distance moved, the last state
const marks = {}; let cur = null;
for (const l of run.stdout.split('\n')) {
  let m = /^mark (\S+)/.exec(l); if (m) { cur = marks[m[1]] = { states: [], sounds: 0 }; continue; }
  if (!cur) continue;
  if (/^sound \d+ pistol$/.test(l)) cur.sounds++;
  m = /^probe \d+ tic (\d+) state 0 ammo (-?\d+) weapon \d+ psp -?\d+ attack (\d) angle (\w+) x (-?\d+) y (-?\d+)/.exec(l);
  if (m) cur.states.push({ tic: +m[1], ammo: +m[2], attack: +m[3], angle: parseInt(m[4], 16), x: +m[5], y: +m[6] });
}
const first = (k) => marks[k]?.states[0], last = (k) => marks[k]?.states.at(-1);
const shots = (k) => (marks[k]?.states.length ? first(k).ammo - last(k).ammo : 0);
const turned = (k) => { const a = (last(k).angle - first(k).angle) >>> 0; return (a >= 2 ** 31 ? a - 2 ** 32 : a) * 360 / 2 ** 32; };
const moved = (k) => Math.hypot(last(k).x - first(k).x, last(k).y - first(k).y);
const fails = [];
const check = (name, ok, what) => { console.log(`${ok ? 'ok  ' : 'FAIL'} chrome ${name}: ${what}`); if (!ok) fails.push(name); };
if (!marks.done) { console.log(run.stdout.split('\n').filter((l) => !/^(probe|frame|sound) /.test(l)).slice(-30).join('\n')); check('run', false, 'the page did not get to its last mark'); }
else {
  for (const k of ['ctrl-left', 'ctrl-right', 'click', 'pad-b', 'pad-rt']) check(k, shots(k) === 1 && marks[k].sounds === 1, `one press: ${shots(k)} shot, ${marks[k].sounds} pistol sound`);
  check('ctrl-held', shots('ctrl-held') >= 4, `held 2.5 s: ${shots('ctrl-held')} shots`);
  check('ctrl-released', marks['ctrl-released'].states.slice(-20).every((s) => !s.attack) && shots('lock') === 0, `released: firing stopped; the click that takes the pointer: ${shots('lock')} shots`);
  check('turn', turned('turn') < -10, `the mouse right, under Pointer Lock: turned ${turned('turn').toFixed(1)} degrees`);
  check('move-fire', moved('move-fire') > 100 && shots('move-fire') >= 1, `Up and Ctrl together: moved ${moved('move-fire').toFixed(0)}, ${shots('move-fire')} shots`);
  const b = marks.blurred.states.slice(-10);
  check('blur', b.length && b.every((s) => !s.attack) && moved('blurred') < 40 && shots('blurred') === 0, `after the focus was lost with Up, Ctrl and the button held: no attack, ${shots('blurred')} shots, moved ${moved('blurred').toFixed(0)} (the slide)`);
}
console.log(fails.length ? `FAIL: ${fails.join(', ')}` : 'PASS'); process.exit(fails.length ? 1 : 0);
