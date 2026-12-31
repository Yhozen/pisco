// SPDX-License-Identifier: GPL-2.0-or-later
// tests/gfx/window.mjs <display> <vkwindow's app.wasm> <vkwindow.exe> <pisco> <a PISCO_HOME with vkwindow installed>: the native host's window (SW_WINDOW, web/gpu/window.mjs)
// on the X server of that number, driven as a person would (x11.mjs). tests/gfx/window.sh starts it.
import { spawn } from 'node:child_process';
import fs from 'node:fs'; import path from 'node:path';
import { openX } from './x11.mjs';
const [display, wasm, exe, pisco, home] = process.argv.slice(2), root = path.resolve(import.meta.dirname, '../..');
let bad = 0; const check = (ok, what, more = '') => { console.log(`${ok ? 'ok  ' : 'FAIL'}  ${what}${ok || !more ? '' : `: ${more}`}`); if (!ok) bad++; };
const soon = async (f, ms = 5000) => { for (const end = Date.now() + ms; ;) { const v = await f(); if (v || Date.now() > end) return v; await new Promise((r) => setTimeout(r, 30)); } };
const start = (env, args = []) => {
  const p = spawn(process.execPath, ['web/run-node.mjs', wasm, exe, ...args], { cwd: root, env: { ...process.env, DISPLAY: `:${display}`, SW_GPU: 'native', ...env } }); p.out = ''; p.err = '';
  p.stdout.on('data', (b) => { p.out += b; }); p.stderr.on('data', (b) => { p.err += b; }); p.ended = new Promise((r) => p.on('exit', r)); p.lines = () => p.out.split(/\r?\n/).filter((l) => l.startsWith('vkwindow: ')).map((l) => l.slice(10)); return p;
};
const near = (a, b) => a.every((v, i) => Math.abs(v - b[i]) <= 1), RED = [255, 0, 0], GREEN = [0, 255, 0], BLUE = [0, 0, 255], GREY = [128, 128, 128], BLACK = [0, 0, 0];
const x = await openX(display);

const p = start({ SW_WINDOW: '640x600' }), w = await x.find('vkwindow').catch((e) => { console.log(p.err.split('\n').slice(-12).join('\n')); console.log(`FAIL  ${e.message}`); process.exit(1); });
await x.to(1, 1); await x.focus(w);
// the picture is 320 x 240: twice as large in 640 x 600, 60 rows of black above it and below
const quarters = async () => { const s = await x.picture(w); return [s, [[160, 180, RED], [480, 180, GREEN], [160, 420, BLUE], [480, 420, GREY], [320, 30, BLACK], [320, 570, BLACK], [2, 61, RED], [637, 538, GREY], [319, 299, RED], [320, 300, GREY]].filter(([a, b, c]) => !near(s.at(a, b), c)).map(([a, b, c]) => `${a},${b} is ${s.at(a, b)}, not ${c}`)]; };
await soon(async () => !(await quarters())[1].length, 15000);
{ const [s, wrong] = await quarters(); check(s.width === 640 && s.height === 600 && !wrong.length, 'the picture in the window: twice its size, in the middle, black above and below, its colours', wrong.join('; ')); }
check(/\[vkwindow\] screen 1024x768/.test(p.err), 'the app is told the size of the screen it is on', p.err.match(/screen .*/)?.[0]);

// the first click takes the mouse and is not the app's. Then what the app is told, in order
const say = async (n) => { await soon(() => p.lines().length >= n + 1); }; let n = 0;
await x.key(17, true); await say(++n); await x.key(17, false); await say(++n);   // W
await x.key(105, true); await say(++n); await x.key(105, false); await say(++n);  // the left arrow
await x.button(1, true); await x.button(1, false); await soon(() => false, 200);
await x.move(3, 3);   // (the first motion only tells where the pointer is)
await x.move(5, 5); await x.move(30, 0); await x.move(-10, 24); await soon(() => false, 100);
await x.button(1, true); await say(n += 2); await x.button(1, false); await say(++n);
await x.button(3, true); await say(++n); await x.button(3, false); await say(++n);
// (winit tells a wheel that is a button, as here, when it is pressed and when it is let go; a real one is an axis, told once)
await x.button(4, true); await x.button(4, false); await say(n += 2); await x.button(5, true); await x.button(5, false); await say(n += 2);
await x.key(30, true); await say(++n);   // A, held while the window loses the keyboard: released
await x.focus(1); await say(++n);
await x.focus(w);
await x.resize(w, 320, 240); const small = await soon(async () => { const s = await x.picture(w); return s.width === 320 && near(s.at(80, 60), RED) && near(s.at(240, 180), GREY) && near(s.at(159, 119), RED) && near(s.at(160, 120), GREY); });
check(small, 'the window made smaller: the picture in it, a pixel for a pixel');
await x.close(w); const code = await Promise.race([p.ended, new Promise((r) => setTimeout(r, 4000, 'still there'))]);
const want = fs.readFileSync(path.join(root, 'fixtures/vulkan/window-expected.txt'), 'utf8').trim().split(/\r?\n/).filter((l) => !l.startsWith('#')).map((l) => l.replace(/^vkwindow: /, '')), had = p.lines().filter((l, i, all) => !(l.startsWith('wheel') && all[i - 1] === l));
check(had.join('\n') === want.join('\n'), `${want.length} lines said: keys, buttons, wheel, motion and the end, as on Windows`, `\n${had.join('\n')}\n--- expected\n${want.join('\n')}`);
check(code === 0, 'closed: the app is told, and ends by itself', `exit ${code}`);
check(/pisco: gpu: .* 0 errors$/m.test(p.err) && /window: \d+ frames shown/.test(p.err), 'no GPU error', p.err.split('\n').filter((l) => /error|window:/.test(l)).join('\n')); p.kill();

// an app that takes no notice of the message is ended five seconds after it
{ const q = start({ SW_WINDOW: '320x240' }, ['--deaf']), v = await x.find('vkwindow'); await x.focus(v);
  await soon(async () => { await x.key(17, true); await x.key(17, false); return q.lines().includes('key 17 up'); }, 15000);   // (before it reads its input, closing ends it at once)
  const t = Date.now(); await x.close(v); const c = await q.ended, s = (Date.now() - t) / 1000;
  check(c === 0 && s > 4.5 && s < 8, 'an app that does not go is ended after five seconds', `exit ${c} after ${s} s`); }
// and a size that is none is said
{ const q = start({ SW_WINDOW: 'large' }), c = await q.ended; check(c !== 0 && /SW_WINDOW=large: full, or <width>x<height>/.test(q.err), 'SW_WINDOW=large: refused, with what it can be', q.err); }

// PISCO Play's way: pisco serve starts the installed app, with the arguments its recipe has for this host
{ const port = 20000 + Math.floor(Math.random() * 12000), O = `http://127.0.0.1:${port}`, none = path.join(home, 'catalogue.json'); fs.writeFileSync(none, '{"apps":[]}');
  const s = spawn(pisco, ['serve'], { cwd: root, stdio: 'ignore', env: { ...process.env, DISPLAY: `:${display}`, PISCO_HOME: path.resolve(home), PISCO_PORT: `${port}`, PISCO_CATALOGUE: path.resolve(none), SW_WINDOW: '320x240' } });
  const get = async (p) => (await fetch(`${O}${p}`)).json(); await soon(async () => get('/v1/version').catch(() => null));
  const token = (await get('/v1/token')).token, ask = (method, p, more = {}) => fetch(`${O}${p}`, { method, headers: { Authorization: `Bearer ${token}` }, ...more }), run = '/v1/apps/vkwindow/run';
  const app = (await get('/v1/apps/vkwindow')); check(app.window === true, 'pisco serve: the app is one for a window of its own', JSON.stringify(app));
  const no = [(await fetch(`${O}${run}`, { method: 'POST' })).status, (await ask('POST', run, { body: '{"args":["x"]}' })).status, (await ask('POST', '/v1/apps/nobody/run')).status];
  check(`${no}` === '401,400,404', 'refused: without the token, with a body, an app that is not here', `${no}`);
  const answer = await ask('POST', run), told = answer.text(), log = () => { try { return fs.readFileSync(path.join(home, 'logs/vkwindow.log'), 'utf8'); } catch { return ''; } };
  const v = await x.find('A window').catch((e) => { console.log(log().split('\n').slice(-12).join('\n')); console.log(`FAIL  ${e.message}`); s.kill(); process.exit(1); }); await x.focus(v);
  const picture = await soon(async () => { const q = await x.picture(v); return near(q.at(80, 60), RED) && near(q.at(240, 180), GREY); }, 15000); check(picture, 'started by it: its window, by its name, with its picture');
  const busy = [(await ask('POST', run)).status, (await ask('DELETE', '/v1/apps/vkwindow')).status]; check(`${busy}` === '409,409', 'while it runs: no second one, and it is not removed', `${busy}`);
  await soon(async () => { await x.key(17, true); await x.key(17, false); return log().includes('key 17 up'); }, 15000);
  const t = Date.now(); await x.close(v); const events = (await told).trim().split('\n').map((l) => JSON.parse(l)).filter((e) => e.event === 'run'), s5 = (Date.now() - t) / 1000, end = events.at(-1);
  check(events.length === 2 && events[0].state === 'running' && end.state === 'ended' && end.code === 0 && end.line === null, 'the stream: it runs, it ended with 0', JSON.stringify(events));
  check(s5 > 4.5 && s5 < 8, 'its arguments there are its recipe\'s (--deaf: ended after five seconds)', `${s5} s`);
  check((await ask('DELETE', '/v1/apps/vkwindow')).status === 200, 'and then it may be removed'); s.kill(); }
x.end(); process.exit(bad ? 1 : 0);
