// SPDX-License-Identifier: GPL-2.0-or-later
// tests/gfx/doomtouch-chrome.mjs (from tests/gfx/doominput.sh with IN_CHROME=1): Doom played by touch in headless
// Chrome, with the controls its listing names (recipes/doom/listing.toml's [touch], given to the page as &touch=, as the
// catalogue's play link does: docs/player.md#touch). The fingers are DevTools touch events (Input.dispatchTouchEvent)
// at the places the page drew each control, on a phone's screen (844 by 390, touch emulation); Doom's -probe lines
// (fixtures/doom/probe.h) say what the game did between two marks, as in doominput-chrome.mjs.
// SHOT=<file.png>: the page as it is while a stick and a button are held.
import { spawn } from 'node:child_process'; import path from 'node:path'; import fs from 'node:fs';
import { readListing, touchOption } from '../../tools/listing.mjs';
const root = path.resolve(path.dirname(new URL(import.meta.url).pathname), '../..'), d = path.join(root, 'out/doom');
const { listing, errors } = readListing(path.join(root, 'recipes/doom/listing.toml'), []);
if (errors.length || !listing.touch) { console.log(`FAIL: recipes/doom/listing.toml has no [touch]: ${errors.join('; ')}`); process.exit(1); }
const option = touchOption(listing.touch);
// a gamepad that is not there until the test says so
const pad = `window.__pad = { connected: false, buttons: new Array(17).fill(0), axes: [0, 0, 0, 0] };
navigator.getGamepads = () => (window.__pad.connected ? [{ connected: true, id: 'stand-in', mapping: 'standard', index: 0, timestamp: performance.now(),
  buttons: window.__pad.buttons.map((v) => ({ pressed: v > 0.5, value: v })), axes: window.__pad.axes }] : []);`;
const sleep = (s) => new Promise((r) => setTimeout(r, s * 1000));

const p = spawn(process.execPath, [path.join(root, 'tools/run-chrome.mjs'), 'wasm/app.wasm', 'game/doom.exe', '-warp', '1', '1', '-skill', '3', '-probe'], {
  cwd: d, env: { ...process.env, STEER: '1', PAGE: `touch=${option}`, INIT_SCRIPT: pad, DURATION: '150', TIMEOUT: '200' } });
let stdout = '', stderr = '', playing, exited = false;
const inLevel = new Promise((r) => { playing = r; });
p.stdout.on('data', (b) => { stdout += b; if (/^probe \d+ tic 70 /m.test(stdout)) playing(true); });
p.stderr.on('data', (b) => { stderr += b; });
const done = new Promise((resolve) => p.on('exit', () => { exited = true; playing(false); setTimeout(() => { p.stdout.destroy(); p.stderr.destroy(); resolve(); }, 500); }));

// a second DevTools client on the page run-chrome.mjs opened (STEER=1: it prints Chrome's port)
let ws = null, id = 0; const waiting = new Map();
const send = (method, params = {}) => new Promise((resolve) => { waiting.set(++id, resolve); ws.send(JSON.stringify({ id, method, params })); });
const evaluate = async (expression) => (await send('Runtime.evaluate', { expression, returnByValue: true })).result?.result?.value;
const mark = (name) => evaluate(`console.log('mark ${name}')`);
const said = {};   // what the page was asked, by name
async function connect() {
  for (let i = 0; i < 100 && !exited; i++) {
    const port = /^steer: DevTools port (\d+)$/m.exec(stdout)?.[1];
    const list = port && await fetch(`http://127.0.0.1:${port}/json`).then((r) => r.json()).catch(() => null);
    const page = list?.find((t) => t.type === 'page' && t.url.includes('/browser/index.html'));
    if (page) { ws = new WebSocket(page.webSocketDebuggerUrl); await new Promise((r, bad) => { ws.onopen = r; ws.onerror = bad; }); ws.onmessage = (e) => { const m = JSON.parse(e.data); waiting.get(m.id)?.(m); waiting.delete(m.id); }; return true; }
    await sleep(0.1);
  }
  return false;
}
// fingers: each a point with an id; a touch event lists the fingers on the glass
const fingers = new Map();
const touch = async (type) => send('Input.dispatchTouchEvent', { type, touchPoints: [...fingers].map(([fid, [x, y]]) => ({ id: fid, x: Math.round(x), y: Math.round(y) })) });
const down = async (fid, [x, y]) => { fingers.set(fid, [x, y]); await touch(fingers.size === 1 ? 'touchStart' : 'touchMove'); };
const move = async (fid, [x, y]) => { fingers.set(fid, [x, y]); await touch('touchMove'); };
const up = async (fid) => { fingers.delete(fid); await touch(fingers.size ? 'touchMove' : 'touchEnd'); };

if (await connect()) {
  // a phone held sideways, before the app opens its input
  await send('Emulation.setDeviceMetricsOverride', { width: 844, height: 390, deviceScaleFactor: 2, mobile: true });
  await send('Emulation.setTouchEmulationEnabled', { enabled: true, maxTouchPoints: 5 });
  if (await inLevel) {
    said.coarse = await evaluate(`matchMedia('(any-pointer: coarse)').matches`);
    said.shownAtStart = await evaluate(`!!document.querySelector('.pisco-touch.shown')`);
    // where the page drew each control: its middle, and half its width
    const at = await evaluate(`Object.fromEntries([...document.querySelectorAll('.pisco-touch [data-control]')].map((e) => { const r = e.getBoundingClientRect(); return [e.dataset.control, [r.left + r.width / 2, r.top + r.height / 2, r.width / 2]]; }))`) || {};
    said.controls = Object.keys(at);
    const c = (name) => at[name]?.slice(0, 2) ?? [0, 0], pushed = (name, dx, dy) => [at[name][0] + dx * at[name][2] * 0.7, at[name][1] + dy * at[name][2] * 0.7];
    if (said.controls.length) {
      await mark('start'); await sleep(1);
      await mark('fire'); await down(1, c('b')); await sleep(0.15); await up(1); await sleep(1.8);
      await mark('fire-held'); await down(1, c('b')); await sleep(2.5); await up(1);
      await mark('fire-released'); await sleep(2);
      await mark('move'); await down(1, c('left-stick')); await move(1, pushed('left-stick', 0, -1)); await sleep(1); await up(1); await sleep(1);
      await mark('turn'); await down(1, c('right-stick')); await move(1, pushed('right-stick', 1, 0)); await sleep(0.5); await up(1); await sleep(1);
      // two fingers: the left thumb holds the stick up while the right presses Fire
      await mark('move-fire'); await down(1, c('left-stick')); await move(1, pushed('left-stick', 0, -1)); await down(2, c('b')); await sleep(0.5);
      if (process.env.SHOT) { const shot = await send('Page.captureScreenshot', { format: 'png' }); if (shot.result?.data) fs.writeFileSync(process.env.SHOT, Buffer.from(shot.result.data, 'base64')); }
      said.held = await evaluate(`[...document.querySelectorAll('.pisco-touch .on')].map((e) => e.dataset.control).join(' ')`);
      await sleep(0.5); await up(2); await up(1);
      await mark('released'); await sleep(2);
      // a real gamepad takes the controls' place, and works; when it goes, they come back
      await evaluate('window.__pad.connected = true'); await sleep(0.5);
      said.shownWithPad = await evaluate(`!!document.querySelector('.pisco-touch.shown')`);
      await mark('pad-b'); await evaluate('window.__pad.buttons[1] = 1'); await sleep(0.2); await evaluate('window.__pad.buttons[1] = 0'); await sleep(1.8);
      await evaluate('window.__pad.connected = false'); await sleep(0.5);
      said.shownAfterPad = await evaluate(`!!document.querySelector('.pisco-touch.shown')`);
      await mark('fire-again'); await down(1, c('b')); await sleep(0.15); await up(1); await sleep(1.8);
      // a finger the browser took away without saying so (a pointer that pressed Fire and never ends): Fire is held,
      // and the next real press and lift of Fire puts it at rest
      await mark('stale'); await evaluate(`document.querySelector('.pisco-touch [data-control="b"]').dispatchEvent(new PointerEvent('pointerdown', { pointerId: 4242, pointerType: 'touch', bubbles: true }))`); await sleep(1.5);
      await down(1, c('b')); await sleep(0.15); await up(1);
      await mark('stale-released'); await sleep(2.5);
      await mark('end'); await sleep(0.2); await mark('done'); await sleep(0.3);
    }
  }
}
p.kill('SIGTERM'); await done; ws?.close();
fs.mkdirSync(path.join(d, 'input'), { recursive: true }); fs.writeFileSync(path.join(d, 'input/touch.txt'), stdout + stderr);

// per mark: shots (ammo spent), pistol sounds, attack seen, the turn, the distance moved (as doominput-chrome.mjs)
const marks = {}; let cur = null;
for (const l of stdout.split('\n')) {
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
const check = (name, ok, what) => { console.log(`${ok ? 'ok  ' : 'FAIL'} touch ${name}: ${what}`); if (!ok) fails.push(name); };
check('controls', listing.touch.pad.every((x) => said.controls?.includes(x.control)) && said.controls.length === listing.touch.pad.length,
  `the page drew ${said.controls?.join(', ') || 'nothing'}; the listing names ${listing.touch.pad.map((x) => x.control).join(', ')}`);
check('shown', said.shownAtStart === true, `on a touchscreen (any-pointer: coarse is ${said.coarse}) the controls are shown before any touch: ${said.shownAtStart}`);
if (!marks.done) { console.log(stdout.split('\n').filter((l) => !/^(probe|frame|sound) /.test(l)).slice(-30).join('\n')); check('run', false, 'the page did not get to its last mark'); }
else {
  for (const k of ['fire', 'pad-b', 'fire-again']) check(k, shots(k) === 1 && marks[k].sounds === 1, `one press: ${shots(k)} shot, ${marks[k].sounds} pistol sound`);
  check('fire-held', shots('fire-held') >= 4, `Fire held 2.5 s: ${shots('fire-held')} shots`);
  check('fire-released', marks['fire-released'].states.slice(-20).every((s) => !s.attack), 'the finger lifted: firing stopped');
  check('move', moved('move') > 100 && shots('move') === 0, `the left stick up for 1 s: moved ${moved('move').toFixed(0)}, ${shots('move')} shots`);
  check('turn', turned('turn') < -10, `the right stick to the right: turned ${turned('turn').toFixed(1)} degrees`);
  check('move-fire', moved('move-fire') > 100 && shots('move-fire') >= 1 && said.held === 'left-stick b', `two fingers, the stick up and Fire: moved ${moved('move-fire').toFixed(0)}, ${shots('move-fire')} shots; held: ${said.held}`);
  const r = marks.released.states.slice(-10);
  check('released', r.length && r.every((s) => !s.attack) && Math.hypot(r.at(-1).x - r[0].x, r.at(-1).y - r[0].y) < 5, 'both fingers lifted: no attack, standing still');
  check('stale', shots('stale') >= 2 && marks['stale-released'].states.slice(-20).every((s) => !s.attack), `a pointer that never ends held Fire (${shots('stale')} shots); after the next press and lift of Fire, firing stopped`);
  check('gamepad', said.shownWithPad === false && said.shownAfterPad === true, `a gamepad connected: the controls shown ${said.shownWithPad}; gone again: ${said.shownAfterPad}`);
}
console.log(fails.length ? `FAIL: ${fails.join(', ')}` : 'PASS'); process.exit(fails.length ? 1 : 0);
