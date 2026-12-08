// SPDX-License-Identifier: GPL-2.0-or-later
// The shell's smoke test: PISCO Play in a real window (Xvfb on a machine with no screen), driven over the DevTools
// protocol as tools/run-chrome.mjs drives Chrome. WebGPU on SwiftShader, so no GPU is needed.
//   cd launcher/shell && npm ci && xvfb-run -a node test/smoke.mjs   (on a desktop: node test/smoke.mjs)
// Full screen needs a window manager (Chromium asks it for _NET_WM_STATE_FULLSCREEN) and a screen larger than the
// window (1280x800):
//   xvfb-run -a -s '-screen 0 1600x1000x24' sh -c 'metacity & node test/smoke.mjs'
// It installs doom (pisco install doom --pull: the official image of this pisco's version) into a scratch
// PISCO_HOME, and checks, on a port of its own (PISCO_PORT):
//   the window on /launcher/ (test/stub, a stand-in for the launcher's pages) from a pisco:// link, cross-origin
//   isolated, with WebGPU; a second instance's link landing in the first window, a bad link refused; other sites
//   sent to the system's browser; the player's frame allowed full screen and the gamepad; F5 and Ctrl+R not reloading;
//   --tv; Doom's first frame and a screenshot that is not blank; the server stopped on quit; a server of the same
//   version reused and left running; another version's an error page.
// Environment: PISCO (default target/release/pisco of this checkout), APP=<program> the packaged app instead of
// `electron .` (the AppImage, or its extracted AppRun), NO_SANDBOX=1 (Electron as root or in a container without user
// namespaces), SHOT=<file.png> where Doom's screenshot goes (default: a temporary folder), TIMEOUT (s, default 120).
import { spawn, execFileSync } from 'node:child_process';
import { createRequire } from 'node:module';
import fs from 'node:fs'; import http from 'node:http'; import os from 'node:os'; import path from 'node:path'; import zlib from 'node:zlib';

const here = path.dirname(new URL(import.meta.url).pathname), shellDir = path.resolve(here, '..'), root = path.resolve(shellDir, '../..');
const pisco = process.env.PISCO || path.join(root, 'target/release/pisco');
const version = execFileSync(pisco, ['--version'], { encoding: 'utf8' }).split('\n')[0].replace(/^pisco /, '').trim();
const tmp = fs.mkdtempSync(path.join(os.tmpdir(), 'pisco-play-smoke-'));
const home = path.join(tmp, 'home'), shot = process.env.SHOT || path.join(tmp, 'doom.png');
const port = 7600 + Math.floor(Math.random() * 300), dbg = port + 1000, ORIGIN = `http://127.0.0.1:${port}`;
const electron = createRequire(import.meta.url)('electron');
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));
setTimeout(() => { console.error('smoke: timed out'); process.exit(124); }, +(process.env.TIMEOUT || 120) * 1000).unref();

let failed = 0;
const check = (ok, what) => { console.log(`${ok ? 'ok  ' : 'FAIL'} ${what}`); if (!ok) failed++; };
const until = async (f, ms = 15000, step = 100) => { for (const end = Date.now() + ms; Date.now() < end; await sleep(step)) { const v = await f().catch(() => null); if (v) return v; } return null; };
const answers = async () => { try { return (await (await fetch(`${ORIGIN}/v1/version`)).json()).pisco; } catch { return null; } };

console.log(`smoke: pisco ${version} (${pisco}), port ${port}, PISCO_HOME ${home}`);
execFileSync(pisco, ['install', 'doom', '--pull'], { env: { ...process.env, PISCO_HOME: home }, stdio: 'inherit' });

const env = { ...process.env, PISCO: pisco, PISCO_HOME: home, PISCO_PORT: String(port), PISCO_LAUNCHER: path.join(here, 'stub'), PISCO_SHELL_GPU: 'swiftshader', PISCO_SHELL_EXTERNAL: 'log',
  XDG_DATA_HOME: path.join(tmp, 'data'), XDG_CONFIG_HOME: path.join(tmp, 'config') };   // (the app's profile, and an AppImage's .desktop entry)
function launch(args, debug = true) {
  const [cmd, pre] = process.env.APP ? [process.env.APP, []] : [electron, [shellDir]];
  const p = spawn(cmd, [...pre, ...(debug ? [`--remote-debugging-port=${dbg}`] : []), ...(process.env.NO_SANDBOX ? ['--no-sandbox'] : []), ...args], { env, stdio: ['ignore', 'pipe', 'pipe'] });
  p.out = '';
  for (const s of [p.stdout, p.stderr]) s.on('data', (d) => { p.out += d; for (const l of String(d).split('\n')) if (/^pisco(-play)?:/.test(l)) console.log(`  | ${l}`); });
  p.done = new Promise((r) => p.on('exit', (code, sig) => r(sig || code)));
  return p;
}
// quit as a person does, by closing the window (SIGTERM would reach the AppImage's runtime, not the app inside)
async function quit(p, c) { c.evaluate('window.close()').catch(() => {}); return Promise.race([p.done, sleep(10000).then(() => { p.kill('SIGKILL'); return 'killed'; })]); }

// the DevTools protocol: the window's page
async function cdp() {
  const t = await until(async () => (await (await fetch(`http://127.0.0.1:${dbg}/json`)).json()).find((x) => x.type === 'page'));
  const ws = new WebSocket(t.webSocketDebuggerUrl);
  await new Promise((r, j) => { ws.onopen = r; ws.onerror = j; });
  let id = 0; const replies = new Map(), events = [];
  ws.onmessage = (e) => { const m = JSON.parse(e.data); if (replies.has(m.id)) { replies.get(m.id)(m); replies.delete(m.id); } else if (m.method) events.push(m); };
  const send = (method, params = {}) => new Promise((r) => { replies.set(++id, r); ws.send(JSON.stringify({ id, method, params })); });
  const evaluate = async (expression, userGesture = false) => (await send('Runtime.evaluate', { expression, awaitPromise: true, returnByValue: true, userGesture })).result?.result?.value;
  const key = async (key, code, keyCode, modifiers = 0) => { for (const type of ['rawKeyDown', 'keyUp']) await send('Input.dispatchKeyEvent', { type, key, code, windowsVirtualKeyCode: keyCode, modifiers }); };
  return { ws, send, evaluate, key, events };
}

// A PNG's pixels (8-bit RGB or RGBA, as Chromium writes its screenshots): the number of colours seen
function colours(png) {
  let i = 8, w, h, ch, idat = [];
  while (i < png.length) {
    const n = png.readUInt32BE(i), type = png.toString('ascii', i + 4, i + 8), d = png.subarray(i + 8, i + 8 + n);
    if (type === 'IHDR') { w = d.readUInt32BE(0); h = d.readUInt32BE(4); ch = d[9] === 6 ? 4 : 3; if (d[8] !== 8) throw new Error('not 8-bit'); }
    if (type === 'IDAT') idat.push(d);
    i += 12 + n;
  }
  const raw = zlib.inflateSync(Buffer.concat(idat)), stride = w * ch, px = Buffer.alloc(stride * h), seen = new Set();
  for (let y = 0; y < h; y++) {
    const f = raw[y * (stride + 1)], src = raw.subarray(y * (stride + 1) + 1, (y + 1) * (stride + 1)), row = px.subarray(y * stride, (y + 1) * stride), up = y ? px.subarray((y - 1) * stride, y * stride) : Buffer.alloc(stride);
    for (let x = 0; x < stride; x++) {
      const a = x >= ch ? row[x - ch] : 0, b = up[x], c = x >= ch ? up[x - ch] : 0;
      const p = a + b - c, pa = Math.abs(p - a), pb = Math.abs(p - b), pc = Math.abs(p - c);
      row[x] = (src[x] + [0, a, b, (a + b) >> 1, pa <= pb && pa <= pc ? a : pb <= pc ? b : c][f]) & 255;
    }
    for (let x = 0; x < stride; x += ch * 7) seen.add(row.readUIntBE(x, 3));
  }
  return { w, h, colours: seen.size };
}

// 1. a pisco:// link, the window, isolation and WebGPU
let t0 = Date.now();
const a = launch(['pisco://play/doom']);
const c = await cdp();
const stub = await until(() => c.evaluate('window.stub'));
const windowMs = Date.now() - t0;
check(stub?.path === '/launcher/game/doom?then=play', `pisco://play/doom lands on ${stub?.path} (${windowMs} ms from start to the page's first script)`);
check(stub?.crossOriginIsolated === true, 'the page is crossOriginIsolated');
check(stub?.gpu === true && stub?.adapter === true, 'navigator.gpu and an adapter (SwiftShader)');
check(/started pisco/.test(a.out), 'a pisco serve was started');
if (/\.AppImage$/.test(process.env.APP || '')) {
  const entry = path.join(tmp, 'data/applications/pisco-play.desktop');
  check(fs.existsSync(entry) && fs.readFileSync(entry, 'utf8').includes('MimeType=x-scheme-handler/pisco;'), `the AppImage wrote its desktop entry, the handler of pisco:// (${entry})`);
}

// 2. a second instance passes its link to the first; a bad link is refused
for (const bad of ['pisco://play/..%2Fetc', 'pisco://play/Doom', 'pisco://play/doom?x=1', 'pisco://erase/doom']) {
  const b = launch([bad], false);
  check(await b.done === 0 && !b.out.includes('window on'), `second instance with ${bad} ends at once`);
}
await sleep(500);
check((await c.evaluate('location.pathname + location.search')) === '/launcher/game/doom?then=play', 'bad links refused: the window stayed');
check((a.out.match(/refused/g) || []).length === 4, 'and said so four times');
const b = launch(['pisco://install/doom'], false);
await b.done;
const moved = await until(() => c.evaluate("window.stub?.path === '/launcher/game/doom?then=install' && window.stub.path"));
check(!!moved, `second instance's pisco://install/doom lands on ${moved} in the first window`);

// 3. other sites: not in the window
await c.evaluate("location.href = 'https://example.com/'");
await sleep(1000);
check((await c.evaluate('location.origin')) === ORIGIN && a.out.includes('external https://example.com/'), 'a link to another site stays out of the window (to the system browser)');
const opened = await c.evaluate("String(window.open('https://example.org/'))");
await sleep(300);
check(opened === 'null' && a.out.includes('external https://example.org/'), 'window.open of another site: denied, to the system browser');

// 4. the player's frame: isolated, full screen and the gamepad allowed
const frame = await c.evaluate(`new Promise((r) => { const f = document.createElement('iframe'); f.allow = 'autoplay; fullscreen; gamepad';
  f.src = '/play/${version}/?app=doom&embed=1'; f.onload = () => { const w = f.contentWindow;
  let pads; try { pads = Array.isArray([...w.navigator.getGamepads()]); } catch (e) { pads = String(e); }
  r({ isolated: w.crossOriginIsolated, fullscreenEnabled: w.document.fullscreenEnabled, gamepads: pads }); }; document.body.append(f); })`);
check(frame?.isolated && frame?.fullscreenEnabled && frame?.gamepads === true, `the player's frame: ${JSON.stringify(frame)}`);
const fs1 = await c.evaluate("document.querySelector('iframe').contentDocument.documentElement.requestFullscreen().then(() => !!document.querySelector('iframe').contentDocument.fullscreenElement, (e) => String(e))", true);
check(fs1 === true, `the frame goes full screen (${fs1})`);
await c.evaluate('document.exitFullscreen().catch(() => {})');
await sleep(500);

// 5. keys: F5 and Ctrl+R reach the page and do not reload it; F11 is full screen
const loadedAt = await c.evaluate('window.stub.loadedAt');
await c.evaluate("window.keys = []; addEventListener('keydown', (e) => keys.push(e.key))");
await c.key('F5', 'F5', 116); await c.key('r', 'KeyR', 82, 2); await c.key('w', 'KeyW', 87, 2);
await sleep(1000);
const keys = await c.evaluate('window.keys');
check((await c.evaluate('window.stub.loadedAt')) === loadedAt && keys?.join() === 'F5,r,w', `F5, Ctrl+R and Ctrl+W sent to the page reach it (${keys}) and do not reload or close it`);
// (F11 is the shell's own key, taken in before-input-event, which keys sent over the DevTools protocol do not pass
// through: F11 is not checked here; --tv, below, checks that full screen works)

// 6. Doom: the player at the top of the window, its messages as its 'pisco' events
await c.send('Runtime.enable');
await c.send('Page.enable');
await c.send('Page.addScriptToEvaluateOnNewDocument', { source: "addEventListener('pisco', (e) => console.log('pisco-msg ' + JSON.stringify(e.detail)))" });
t0 = Date.now();
await c.evaluate(`location.href = '/play/${version}/?app=doom&autostart=1'`);
const msg = (type) => c.events.filter((e) => e.method === 'Runtime.consoleAPICalled').map((e) => String(e.params.args[0]?.value)).filter((s) => s.startsWith('pisco-msg ')).map((s) => JSON.parse(s.slice(10))).find((m) => m.type === type);
const first = await until(async () => msg('first-frame') || msg('crash') || msg('unsupported'), 60000);
check(first?.type === 'first-frame', `Doom's first frame: ${JSON.stringify(first)} (${Date.now() - t0} ms from the navigation)`);
await sleep(3000);
const png = Buffer.from((await c.send('Page.captureScreenshot', { format: 'png' })).result.data, 'base64');
fs.writeFileSync(shot, png);
const px = colours(png);
check(px.colours > 32, `the screenshot is not blank: ${px.w}x${px.h}, ${px.colours} colours sampled (${shot})`);

// 7. quit: the server it started stops with it
check(await quit(a, c) !== 'killed' && (await until(async () => !(await answers()), 5000)) === true,'on quit, the pisco serve it started is stopped');

// 8. a pisco serve of this version already running: reused, and left running
const own = spawn(pisco, ['serve'], { env: { ...env, PISCO_LAUNCHER: path.join(here, 'stub') }, stdio: 'ignore' });
await until(answers);
const r = launch(['--tv']);
const rc = await cdp();
const rs = await until(() => rc.evaluate('window.stub'));
check(rs?.path === '/launcher/tv' && /reusing pisco/.test(r.out), `a running pisco ${version} is reused; --tv opens the controller mode (${rs?.path})`);
const size = await until(() => rc.evaluate("innerWidth === screen.width && innerHeight === screen.height && [innerWidth, innerHeight].join('x')"), 5000);
check(!!size, `--tv: full screen (${size || await rc.evaluate("[innerWidth, innerHeight, screen.width, screen.height].join()")})`);
await quit(r, rc);
check((await answers()) === version, 'and left running when the app quits');
own.kill(); await new Promise((r) => own.on('exit', r));

// 9. another version on the port: an error page that says so
const fake = http.createServer((q, s) => { s.setHeader('content-type', 'application/json'); s.end(JSON.stringify({ pisco: '0.0.1', abi: 'x', api: 1, port })); });
await new Promise((r) => fake.listen(port, '127.0.0.1', r));
const e = launch([]);
const ec = await cdp();
const text = await until(() => ec.evaluate("location.protocol === 'data:' && document.body.innerText"));
check(/pisco 0\.0\.1/.test(text || '') && /Stop it/.test(text || ''), `another version on the port: "${(text || '').split('\n')[0]}"`);
await quit(e, ec); fake.close();

console.log(failed ? `smoke: ${failed} failed` : 'smoke: all passed');
for (const d of ['home', 'data', 'config']) fs.rmSync(path.join(tmp, d), { recursive: true, force: true });   // (the screenshot stays)
process.exit(failed ? 1 : 0);
