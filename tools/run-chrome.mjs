// SPDX-License-Identifier: GPL-2.0-or-later
// Runs a lifted title in headless Chrome and prints its output: node tools/run-chrome.mjs <title.wasm> <title.exe> [args...]
//   or an app image: node tools/run-chrome.mjs <image> [args...] (web/image.mjs; its shots go to <image>-shots/)
// Starts tools/serve.mjs and Chrome, follows the page console through the DevTools protocol. WebGPU runs on
// SwiftShader (Chrome's CPU Vulkan), as in Horizon's WEB.md, so no GPU is needed.
// Environment: TIMEOUT (s, default 600), PAGE ('pace=off&hash=1': more page options), and the runtime's own SW_*
//   settings as the Node host takes them (SW_TRACE, SW_STRICT, SW_CLOCK=<microseconds a frame>: a virtual clock, ...);
//   SW_SESSION=<session.json> plays a scripted session (Windows desktop apps), and the frame presented at each of
//   its `shot` steps is saved as <the wasm's folder>/shots/<name>.png;
//   CAPTURE=<out.mp4> record the presented frames and the audio; DURATION=<s> then stop the app (it is
//   recorded until then; the page's text is printed, and SCREENSHOT taken); KEYS=<json> key presses for the page, [[ms, code, keyCode, down, label?], ...] (a label
//   marks the recording); RELOAD_AT=<s> load the page again then (a new app process, the same browser profile:
//   what the app stored survives), with KEYS2 for the new page; CHROME_PROFILE=<folder> keep the browser's profile
//   there (OPFS: what apps stored) and use it again next time, with PORT=<n> for the same origin (OPFS is per origin);
//   SCREENSHOT=<out.png> the page as it is when the app ends (an app that prints: its text, in the page's colours);
//   TYPE=<text> typed into the page as key presses after TYPE_AT seconds (default 5), a newline as Enter (a machine's
//   console, rt/microvm-x64), or TYPE_AT seconds after the first line of the page's console that matches TYPE_ON=<regex>
//   (default then 1), and TYPE2 after TYPE2_AT (default 10); and then EVAL=<expression> evaluated in the page (a click, a file dropped); STATES=<folder> the
//   server keeps machines' state files there (tools/serve.mjs --states, web/browser/state.js); END_ON=<regex> end (and
//   take SCREENSHOT) when a line of the page's console matches it
import { spawn } from 'node:child_process'; import path from 'node:path'; import fs from 'node:fs'; import os from 'node:os';
import { sessionEnv, sessionSteps } from '../web/session.mjs';
import { isImageDir } from '../web/image.mjs';
const argv = process.argv.slice(2), image = (await isImageDir(argv[0])) ? path.resolve(argv[0]) : null;
const [wasm, exe, ...args] = image ? [null, null, ...argv.slice(1)] : argv;
const root = path.resolve(path.dirname(new URL(import.meta.url).pathname), '..');
const port = +(process.env.PORT || 8000 + Math.floor(Math.random() * 1000)), dbg = port + 1000;
const capture = process.env.CAPTURE ? path.resolve(process.env.CAPTURE) : null;
const dirs = image ? [image] : [path.dirname(path.resolve(wasm)), path.dirname(path.resolve(exe))];
const shots = image ? `${image}-shots` : path.join(path.dirname(path.resolve(wasm)), 'shots');
const server = spawn(process.execPath, [path.join(root, 'tools/serve.mjs'), port, path.join(root, 'web'), ...dirs, ...(capture ? ['--capture', capture] : []),
  '--shots', shots, ...(process.env.STATES ? ['--states', process.env.STATES] : [])], { stdio: 'inherit' });
// the runtime's settings for the page: every SW_* of the environment (SW_TRACE has its own, older, page option), the session as its steps
const settings = Object.entries(process.env).filter(([k]) => k.startsWith('SW_') && k !== 'SW_TRACE' && k !== 'SW_SESSION');
if (process.env.SW_SESSION) {
  const s = JSON.parse(fs.readFileSync(process.env.SW_SESSION, 'utf8'));
  settings.push(['SW_SESSION_STEPS', sessionSteps(s)]);
  for (const [k, v] of Object.entries(sessionEnv(s))) if (!process.env[k]) settings.push([k, v]);
}
const keepProfile = !!process.env.CHROME_PROFILE;
const profile = keepProfile ? path.resolve(process.env.CHROME_PROFILE) : fs.mkdtempSync(path.join(os.tmpdir(), 'pisco-chrome-'));
fs.mkdirSync(profile, { recursive: true });
const gpuFlags = ['--enable-unsafe-webgpu', '--enable-features=Vulkan', '--use-vulkan=swiftshader', '--use-webgpu-adapter=swiftshader', '--enable-unsafe-swiftshader', '--use-angle=swiftshader', '--use-gl=angle', '--autoplay-policy=no-user-gesture-required'];
const chrome = spawn('google-chrome', ['--headless=new', `--remote-debugging-port=${dbg}`, `--user-data-dir=${profile}`, '--no-first-run', '--no-sandbox', '--window-size=1100,720', ...gpuFlags, 'about:blank'], { stdio: 'ignore' });
let ending = false;
const done = async (code) => {
  if (ending) return; ending = true;
  if (capture) { try { console.log(await (await fetch(`http://127.0.0.1:${port}/capture/end`, { method: 'POST' })).text()); } catch (e) { console.error(`capture: ${e.message}`); } }
  chrome.kill(); server.kill();
  if (keepProfile) await new Promise((r) => (chrome.exitCode !== null ? r() : chrome.on('exit', r)));   // the profile is written when Chrome ends
  else try { fs.rmSync(profile, { recursive: true, force: true }); } catch {}
  process.exit(code);
};
setTimeout(() => { console.error('timed out'); done(124); }, +(process.env.TIMEOUT || 600) * 1000);
// at DURATION: the page's text to the standard output (an app that draws with escapes prints no lines), and SCREENSHOT
if (process.env.DURATION) setTimeout(() => { console.log(`stopping after ${process.env.DURATION} s`); textId = ++id; ws.send(JSON.stringify({ id: textId, method: 'Runtime.evaluate', params: { expression: "document.getElementById('out').innerText" } })); }, +process.env.DURATION * 1000);
let targets;
for (let i = 0; i < 100 && !targets; i++) { await new Promise((r) => setTimeout(r, 200)); try { targets = await (await fetch(`http://127.0.0.1:${dbg}/json`)).json(); } catch {} }
const page = targets.find((t) => t.type === 'page');
const ws = new WebSocket(page.webSocketDebuggerUrl);
const typing = process.env.TYPE || process.env.EVAL;
let typeOn = typing && process.env.TYPE_ON ? new RegExp(process.env.TYPE_ON) : null;
const type = () => { for (const ch of (process.env.TYPE || '').replace(/\\n/g, '\n')) {
  const key = ch === '\n' ? 'Enter' : ch, text = ch === '\n' ? '\r' : ch;
  send('Input.dispatchKeyEvent', { type: 'keyDown', key, text }); send('Input.dispatchKeyEvent', { type: 'keyUp', key });
} if (process.env.EVAL) send('Runtime.evaluate', { expression: process.env.EVAL, awaitPromise: true }); };
let id = 0, url = '', shotId = 0, textId = 0, exitCode = 0; const send = (method, params = {}) => ws.send(JSON.stringify({ id: ++id, method, params }));
ws.onmessage = (e) => {
  const m = JSON.parse(e.data);
  if (m.method === 'Runtime.consoleAPICalled') {
    const s = m.params.args.map((a) => a.value ?? a.description ?? '').join(' ');
    const x = s.match(/^pisco exit (-?\d+)$/) || (process.env.END_ON && new RegExp(process.env.END_ON).test(s) && (console.log(s), [s, '0']));
    if (typeOn && typeOn.test(s)) { typeOn = null; setTimeout(type, +(process.env.TYPE_AT || 1) * 1000); }
    if (x && process.env.SCREENSHOT) { shotId = ++id; exitCode = +x[1]; ws.send(JSON.stringify({ id: shotId, method: 'Page.captureScreenshot', params: { format: 'png', captureBeyondViewport: true } })); }
    else if (x) done(+x[1]); else console.log(s);
  }
  if (textId && m.id === textId) { console.log(`page text:\n${m.result?.result?.value ?? ''}`); if (process.env.SCREENSHOT) { shotId = ++id; ws.send(JSON.stringify({ id: shotId, method: 'Page.captureScreenshot', params: { format: 'png', captureBeyondViewport: true } })); } else done(0); }
  if (shotId && m.id === shotId) { if (m.result?.data) fs.writeFileSync(process.env.SCREENSHOT, Buffer.from(m.result.data, 'base64')); done(exitCode); }
  if (m.method === 'Runtime.exceptionThrown') console.error('page exception:', m.params.exceptionDetails.exception?.description || m.params.exceptionDetails.text);
};
ws.onopen = () => {
  send('Runtime.enable');
  url = `http://127.0.0.1:${port}/browser/index.html?${image ? 'image=/files/0/' : `wasm=/files/0/${path.basename(wasm)}&exe=/files/1/${path.basename(exe)}`}&args=${encodeURIComponent(args.join(' '))}${process.env.SW_TRACE ? `&trace=${process.env.SW_TRACE}` : ''}${capture ? '&capture=1' : ''}${settings.map(([k, v]) => `&${k}=${encodeURIComponent(v)}`).join('')}${process.env.PAGE ? '&' + process.env.PAGE : ''}`;
  send('Page.navigate', { url });
  if (process.env.KEYS) setTimeout(() => send('Runtime.evaluate', { expression: `window.swKeys && window.swKeys(${process.env.KEYS})` }), 3000);
  if (typing && !typeOn) setTimeout(type, +(process.env.TYPE_AT || 5) * 1000);
  if (process.env.TYPE2) setTimeout(() => { for (const ch of process.env.TYPE2.replace(/\\n/g, '\n')) { const key = ch === '\n' ? 'Enter' : ch, text = ch === '\n' ? '\r' : ch; send('Input.dispatchKeyEvent', { type: 'keyDown', key, text }); send('Input.dispatchKeyEvent', { type: 'keyUp', key }); } }, +(process.env.TYPE2_AT || 10) * 1000);
  if (process.env.RELOAD_AT) setTimeout(async () => {
    console.log('reloading the page');
    if (capture) await fetch(`http://127.0.0.1:${port}/capture/mark`, { method: 'POST', body: JSON.stringify({ label: 'reload', time: Date.now() }) }).catch(() => {});
    send('Page.navigate', { url });
    if (process.env.KEYS2) setTimeout(() => send('Runtime.evaluate', { expression: `window.swKeys && window.swKeys(${process.env.KEYS2})` }), 3000);
  }, +process.env.RELOAD_AT * 1000);
};
