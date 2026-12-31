// SPDX-License-Identifier: GPL-2.0-or-later
// Runs a lifted title in headless Chrome and prints its output: node tools/run-chrome.mjs <title.wasm> <title.exe> [args...]
//   or an app image: node tools/run-chrome.mjs <image> [args...] (web/image.mjs; its shots go to <image>-shots/)
//   or an app of a tree tools/web-export.mjs wrote: node tools/run-chrome.mjs <tree> <app> [args...], the tree served
//   as it is, as any web server would (/play/<version>/?app=<app>; VERSION=<v> when it has several)
//   or a page another server serves: URL=<address> node tools/run-chrome.mjs (`pisco open --no-browser`'s address)
//   or a GPU capture drawn again (web/gpu/capture.js; tools/gpu-replay.mjs --chrome): node tools/run-chrome.mjs <capture
//   folder>, the page web/browser/replay.html, its last frame saved as <capture folder>/shots/gpu-replay.png
// SW_ROOT=<folder>: a Windows app whose exe lies below its game's root (<folder>/G1R/Binaries/Win64/x.exe): the folder is
// served, and is C:\Game to the app, whose paths and current folder are where its exe is there, as in an image and as
// web/run-node.mjs does (SW_EXE='C:\...\x.exe': another place on the drive).
// Starts tools/serve.mjs and Chrome, follows the page console through the DevTools protocol. WebGPU runs on
// SwiftShader (Chrome's CPU Vulkan), as in Horizon's WEB.md, so no GPU is needed.
// Environment: CHROME (its binary, or a script that starts it and leaves its error output alone, where Chrome says its port; by default google-chrome, or Chrome's app on macOS), TIMEOUT (s, default 600), PAGE ('pace=off&hash=1': more page options), and the runtime's own SW_*
//   settings as the Node host takes them (SW_TRACE, SW_STRICT, SW_CLOCK=<microseconds a frame>: a virtual clock, ...);
//   SW_SESSION=<session.json> plays a scripted session (Windows desktop apps), and the frame presented at each of
//   its `shot` steps is saved as <the wasm's folder>/shots/<name>.png;
//   CAPTURE=<out.mp4> record the presented frames and the audio; DURATION=<s> then stop the app (it is
//   recorded until then); KEYS=<json> key presses for the page, [[ms, code, keyCode, down, label?], ...] (a label
//   marks the recording); RELOAD_AT=<s> load the page again then (a new app process, the same browser profile:
//   what the app stored survives), with KEYS2 for the new page; CHROME_PROFILE=<folder> keep the browser's profile
//   there (OPFS: what apps stored) and use it again next time, with PORT=<n> for the same origin (OPFS is per origin):
//   the port of the page's server, else one the system gives; one that another program has ends the run;
//   SCREENSHOT=<out.png> the page as it is when the app ends (an app that prints: its text, in the page's colours);
//   TYPE=<text> typed into the page as key presses after TYPE_AT seconds (default 5), a newline as Enter; TAPS=<s>:<x>,<y>;... clicks at those times, at those points of the app's screen (its
//   own pixels; a React Native app takes a click as a touch); PRESS=<s>:<key>;... keys pressed at those times, by name
//   SHOTS_AT=<s>,<s>... screenshots of the page at those times (SHOTS=<path prefix>: <prefix>-<s>.png);
//   INPUT=<json> real input for the page, [[s, method, params], ...]: DevTools protocol commands (Input.dispatchKeyEvent,
//   Input.dispatchMouseEvent, Runtime.evaluate, Page.captureScreenshot: <SHOTS>-input-<s>.png, ...) sent that many seconds after the first console line that matches
//   INPUT_AFTER (a regular expression; default: the first line); INIT_SCRIPT=<js> runs in the page before its own
//   scripts (Page.addScriptToEvaluateOnNewDocument: a stand-in gamepad, say);
//   TRACE=<out.json> a Chrome trace with the CPU profile of every thread (the app's workers too), TRACE_AT=<s>,<s>:
//   from that many seconds after the page is opened, for that many (default 30,10); tools/trace-top.mjs reads it
//   GPU=host: WebGPU on the machine's own GPU instead of SwiftShader (a Mac's Metal: frames a second as a person gets them)
//   CPU_PROFILE=<prefix> CPU_PROFILE_AT=<from>,<to> (s): the page's workers profiled between those times (V8's
//   sampler), each into <prefix>-<n>.cpuprofile (Chrome's DevTools opens it), and the functions with the most samples
//   printed (where the app's worker spends its time)
//   SW_GPU_CAPTURE=<folder under out/>: the page's GPU capture (web/gpu/capture.js) written there, with the frame it
//   ends on as <shots>/gpu-capture.png (SW_GPU_CAPTURE_FROM or SW_GPU_CAPTURE_AT, SW_GPU_CAPTURE_FRAMES: which frames)
//   SW_DEBUG_RUN=<folder>: a debug run of the page (docs/debug-runs.md, "A game in a page"): each frame's time, the back end's
//   counters, what was printed and how it ended, kept by the page's server as <folder>/<run>/ (tools/debug-run.mjs reads it).
//   The folder is one of runs, and none the server serves (on the native host the same variable names the one run's own
//   folder). SW_DEBUG_TAGS=<name>=<value>,... as on the native host. A run that is stopped here (DURATION, TIMEOUT) is
//   ended first, so that it has its last sample, its log and its end. With URL= the address is used as it is written: a run
//   is recorded when it has &SW_DEBUG_RUN=1 itself, and that page's own server keeps it
//   WORKERS=1: the page's workers as Chrome counts them, said at the end ("workers: <n> started, <n> at once at most, <n>
//   at the end")
//   NET=1: what the page and its workers fetched, said at the end ("network: <requests> requests, <bytes> bytes")
//   PIPELINES=<file>: the GPU back end's pipelines' record (web/gpu/pipelines.js: this run's pipeline keys, with those of
//   the runs before it in the profile's OPFS) written there when the app ends: what a recipe's `[shaders] pipelines` ships
//   STEER=1: Chrome's DevTools port is printed when the page is there ("steer: DevTools port <n>"): tools/steer.mjs
//   sends the open app keys and mouse and takes pictures step by step, tools/where.mjs samples its threads
//   (Chrome is started so that its page stays in the foreground when the display sleeps: a run's speed does not depend on it)
//   CHROME_ARGS=<flags> more for Chrome (`--disable-extensions`: a browser whose installed extensions get in the way of
//   the workers' synchronous requests, which then fail with a NetworkError); CHROME_LOG=1 Chrome's own log on stderr
import { spawn } from 'node:child_process'; import path from 'node:path'; import fs from 'node:fs'; import os from 'node:os';
import { sessionEnv, sessionSteps } from '../web/session.mjs';
import { isImageDir, isWindowsExe, rootedApp, asText } from '../web/image.mjs';
import { captureFolder } from '../web/gpu/capture-node.mjs';
import { leave } from '../web/leave.mjs';
const given = process.env.URL, argv = process.argv.slice(2), image = !given && (await isImageDir(argv[0])) ? path.resolve(argv[0]) : null;
const tree = !given && !image && fs.existsSync(path.join(argv[0], 'play')) ? path.resolve(argv[0]) : null;
const replayDir = !given && !image && !tree && argv[0] && fs.existsSync(path.join(argv[0], 'capture.json')) ? path.resolve(argv[0]) : null;
let gpuCapture = null;
try { gpuCapture = process.env.SW_GPU_CAPTURE ? captureFolder(process.env.SW_GPU_CAPTURE) : null; } catch (e) { console.error(e.message); process.exit(2); }
const version = tree && (process.env.VERSION || fs.readdirSync(path.join(tree, 'play'))[0]), app = tree && argv[1];
const [wasm, exe, ...args] = image || replayDir ? [null, null, ...argv.slice(1)] : tree ? [null, null, ...argv.slice(2)] : argv;
const root = path.resolve(path.dirname(new URL(import.meta.url).pathname), '..');
// SW_ROOT: the exe's path below it, `/` between names
let below = null;
if (process.env.SW_ROOT && exe && !given) {
  const b = Buffer.alloc(4096), fd = fs.openSync(exe, 'r'); fs.readSync(fd, b, 0, 4096, 0); fs.closeSync(fd);
  if (isWindowsExe(b)) {
    const parts = path.relative(process.env.SW_ROOT, exe).split(path.sep); below = parts.join('/');
    try { if (parts[0] === '..' || path.isAbsolute(below)) throw new Error(`${exe} is not below SW_ROOT=${process.env.SW_ROOT}`); rootedApp(below, process.env.SW_EXE); } catch (e) { console.error(`run-chrome: ${e.message}`); process.exit(2); }
  }
}
const capture = process.env.CAPTURE ? path.resolve(process.env.CAPTURE) : null;
const dirs = given ? [] : image ? [image] : replayDir ? [replayDir] : tree ? [] : [path.dirname(path.resolve(wasm)), below ? path.resolve(process.env.SW_ROOT) : path.dirname(path.resolve(exe))];
const shots = given ? null : image ? `${image}-shots` : replayDir ? path.join(replayDir, 'shots') : tree ? path.join(tree, `${app}-shots`) : path.join(path.dirname(path.resolve(wasm)), 'shots');
// The page's server: at PORT, or at a port the system gives it, which it tells once it has it. (Not one looked for here and
// found free: two runs that started together found the same one free, and one of them showed the other's page.) A server
// that cannot have PORT has said so, and ends the run
const runs = !given && process.env.SW_DEBUG_RUN ? path.resolve(process.env.SW_DEBUG_RUN) : null;   // (where the page's server keeps the debug run)
const recorded = !!runs || /[?&]SW_DEBUG_RUN=/.test(given ?? '');
if (given && process.env.SW_DEBUG_RUN && !recorded) console.error('run-chrome: SW_DEBUG_RUN with URL=: the address is used as it is written, and no run is recorded. Add &SW_DEBUG_RUN=1 to it: the server of that page keeps the run');
const server = given ? null : spawn(process.execPath, [path.join(root, 'tools/serve.mjs'), +(process.env.PORT || 0), tree || path.join(root, 'web'), ...dirs, ...(capture ? ['--capture', capture] : []), ...(gpuCapture ? ['--gpu-capture', gpuCapture] : []), ...(runs ? ['--runs', runs] : []),
  '--shots', shots, '--parent', String(process.pid)], { stdio: ['inherit', 'inherit', 'inherit', 'ipc'] });
let port = 0;
const serving = !server ? Promise.resolve() : new Promise((ok) => {
  server.once('message', (m) => { port = m.port; server.disconnect(); ok(); });
  server.once('exit', () => { if (port || ending) return; console.error(`run-chrome: no server for the page${+process.env.PORT ? ` on port ${process.env.PORT}` : ''}`); done(1); });
});
// the runtime's settings for the page: every SW_* of the environment (SW_TRACE has its own, older, page option), the session as its steps
const settings = Object.entries(process.env).filter(([k]) => k.startsWith('SW_') && k !== 'SW_TRACE' && k !== 'SW_SESSION' && k !== 'SW_ROOT').map(([k, v]) => (k === 'SW_DEBUG_RUN' && runs ? [k, '1'] : [k, v]));   // (the folder is the server's to know)
if (process.env.SW_SESSION) {
  const s = JSON.parse(fs.readFileSync(process.env.SW_SESSION, 'utf8'));
  settings.push(['SW_SESSION_STEPS', sessionSteps(s)]);
  for (const [k, v] of Object.entries(sessionEnv(s))) if (!process.env[k]) settings.push([k, v]);
}
const keepProfile = !!process.env.CHROME_PROFILE;
// ended from outside (a test that has seen enough, Ctrl-C, a closed terminal): Chrome and the server end with it, not after
// it. Said before there is a profile or a Chrome to leave behind (`done` is below, and there before a signal is heard)
for (const [signal, code] of [['SIGTERM', 143], ['SIGINT', 130], ['SIGHUP', 129], ['SIGQUIT', 131]]) process.on(signal, () => done(code));
const profile = keepProfile ? path.resolve(process.env.CHROME_PROFILE) : fs.mkdtempSync(path.join(os.tmpdir(), 'pisco-chrome-'));
fs.mkdirSync(profile, { recursive: true });
// GPU=host: the machine's own GPU (Metal on a Mac, as a person's browser has it), not SwiftShader: for frames a second
const gpuFlags = process.env.GPU === 'host' ? ['--enable-unsafe-webgpu', '--autoplay-policy=no-user-gesture-required']
  : ['--enable-unsafe-webgpu', '--enable-features=Vulkan', '--use-vulkan=swiftshader', '--use-webgpu-adapter=swiftshader', '--enable-unsafe-swiftshader', '--use-angle=swiftshader', '--use-gl=angle', '--autoplay-policy=no-user-gesture-required'];
// Chrome: google-chrome on Linux, the app's binary on macOS, or CHROME=<path>
const chromeBin = process.env.CHROME || (process.platform === 'darwin' ? '/Applications/Google Chrome.app/Contents/MacOS/Google Chrome' : 'google-chrome');
// On Linux Chrome makes folders of its own in the temporary folder (its lock's socket, a fetcher's), and leaves them when a
// signal ends it: they go into the temporary profile, and with it. Not where the socket's path would be too long (107 bytes)
const chromeTmp = process.platform === 'linux' && !keepProfile && profile.length < 60 ? path.join(profile, 'tmp') : null;
if (chromeTmp) fs.mkdirSync(chromeTmp);
// The page stays in the foreground: when the display goes to sleep or the screen is locked, Chrome on macOS calls every
// window hidden, stops the page's frames, slows its timers and gives its process a background priority (measured: a
// worker's loop at a third of its speed, a game at 8 frames a second where it had 38, with no line about it anywhere).
// The first flag keeps the page visible, the second keeps the priority if something else hides it.
const foreground = ['--disable-backgrounding-occluded-windows', '--disable-renderer-backgrounding'];
const chrome = spawn(chromeBin, ['--headless=new', '--remote-debugging-port=0', `--user-data-dir=${profile}`, '--no-first-run', '--no-sandbox', '--window-size=1100,720', ...foreground, ...gpuFlags, ...(process.env.CHROME_LOG ? ['--enable-logging=stderr', '--v=0'] : []), ...(process.env.CHROME_ARGS ? process.env.CHROME_ARGS.split(' ') : []), 'about:blank'], { detached: true, env: chromeTmp ? { ...process.env, TMPDIR: chromeTmp } : process.env, stdio: ['ignore', 'ignore', 'pipe'] });
// Chrome's DevTools port is one the system gives it, and Chrome says it on its error output: so it is this Chrome's and no
// other's. (It is in the profile too, but there a second run on a kept profile found the first one's.)
let dbg = 0, errors = '';
chrome.stderr?.on('data', (b) => {
  if (process.env.CHROME_LOG) process.stderr.write(b);
  if (dbg) return;
  errors += b; dbg = +(/^DevTools listening on ws:\/\/[^/]*:(\d+)\//m.exec(errors)?.[1] ?? 0); errors = errors.slice(-500);
});
// Chrome is a process group of its own (detached), its zygotes, GPU process, services and pages in it: what this program
// started, and nothing else's. (Its crash handler leaves the group, and ends by itself with Chrome.) A helper still
// starting when the browser ends made the profile's folder again after it was removed, so the group is ended with the
// browser, however that ended. A kept profile's helpers have 2 s to write what they hold. (Ctrl-C in a terminal reaches
// this program only, which ends Chrome: `done` below)
let groupEnded = false;   // (its number may be another's after that)
const group = (signal) => { try { process.kill(-chrome.pid, signal); return true; } catch { return false; } };   // false: nobody is in it
const chromeEnded = new Promise((r) => chrome.once('exit', async (status, signal) => {
  for (let i = 0; keepProfile && i < 100 && group(0); i++) await new Promise((r) => setTimeout(r, 20));
  group('SIGKILL'); groupEnded = true; r();
  if (!ending) { console.error(`Chrome ended by itself (${signal ?? `status ${status}`})`); done(133); }   // (as for a page that crashed)
}));
// (no such program: it never started, so nothing ends but the server)
chrome.on('error', (e) => { if (chrome.pid) return; console.error(`run-chrome: Chrome did not start: ${e.message}`); server?.kill(); removeProfile(); process.exit(1); });
const OPENED = 'the page was opened';
const fetched = { requests: 0, bytes: 0 };   // (NET)
const live = { started: 0, now: 0, most: 0 };   // (WORKERS: the page's workers)
let ending = false, pageOpen = null;   // (pageOpen: asks the page to end its debug run, once there is a page to ask)
const done = async (code) => {
  if (ending) return; ending = true;
  if (process.env.WORKERS) console.log(`workers: ${live.started} started, ${live.most} at once at most, ${live.now} at the end`);
  if (process.env.NET) console.log(`network: ${fetched.requests} requests, ${fetched.bytes} bytes`);
  if (capture) { try { console.log(await (await fetch(`http://127.0.0.1:${port}/capture/end`, { method: 'POST' })).text()); } catch (e) { console.error(`capture: ${e.message}`); } }
  // (a debug run of an app that still runs is ended by its page, which sends its last sample, its log and its end: 15 s for it)
  if (recorded && pageOpen) { let t; await Promise.race([pageOpen().catch(() => {}), new Promise((go) => { t = setTimeout(go, 15000); })]); clearTimeout(t); }
  chrome.kill(); server?.kill();
  // Chrome writes its profile while it ends: a kept one is whole only then, and a temporary one deleted before that came
  // back. One whose profile is not kept has 10 s for it
  const slow = keepProfile ? null : setTimeout(() => chrome.kill('SIGKILL'), 10000);
  await chromeEnded; clearTimeout(slow); removeProfile();
  leave(code);
};
// A helper being ended may still write: tried again until the folder is gone, 2 s at most. (Not with
// rmSync's own maxRetries: it gave up at times while another process made and took away files there)
const removeProfile = () => {
  for (const end = Date.now() + 2000; !keepProfile;) {
    let why = 'it came back'; try { fs.rmSync(profile, { recursive: true, force: true }); } catch (e) { why = e.message; }
    if (!fs.existsSync(profile)) return;
    if (Date.now() > end) { console.error(`run-chrome: ${profile} is left: ${why}`); return; }
    Atomics.wait(new Int32Array(new SharedArrayBuffer(4)), 0, 0, 20);
  }
};
// However this program ends (an error nobody caught, say), its Chrome does not outlive it: this one, by its group, no other
process.on('exit', () => { if (!groupEnded) group('SIGKILL'); removeProfile(); });
// Nobody reads the output any more (`| head`): the next line is an error, and the run ends as at a signal
for (const out of [process.stdout, process.stderr]) out.on('error', () => done(141));
// how far the run got, for one that TIMEOUT ends: a page that hangs otherwise leaves nothing to look at
let stage = 'Chrome does not answer', lastLine = null;
setTimeout(async () => {
  // (the address Chrome says its page is at: about:blank still, or ours)
  const at = stage !== OPENED ? '' : await fetch(`http://127.0.0.1:${dbg}/json`, { signal: AbortSignal.timeout(5000) }).then((r) => r.json()).then((t) => `the page is at ${t.find((x) => x.id === page.id)?.url ?? 'no address: it is gone'}`, (e) => `Chrome does not say where the page is (${e.name})`);
  console.error(`timed out: ${stage}${stage === OPENED ? `${lastLine === null ? ', and printed nothing' : `; its last line: ${lastLine}`}; Page.navigate: ${navigated ?? 'no answer'}; ${at}` : ''}`); done(124);
}, +(process.env.TIMEOUT || 600) * 1000);
if (process.env.DURATION) setTimeout(() => { console.log(`stopping after ${process.env.DURATION} s`); done(0); }, +process.env.DURATION * 1000);
// Chrome's DevTools answer before it has a page: asked until one of its targets is a page, 60 s at most (a page that is
// there at once is found at the first answer, as before)
let page;
for (let i = 0; i < 300 && !page; i++) {
  await new Promise((r) => setTimeout(r, 200));
  if (!dbg) continue;
  try { const targets = await (await fetch(`http://127.0.0.1:${dbg}/json`)).json(); stage = 'Chrome has no page'; page = targets.find((t) => t.type === 'page'); } catch {}
}
if (!page) { console.error(`run-chrome: ${stage} after 60 s`); await done(1); }
if (process.env.STEER) console.log(`steer: DevTools port ${dbg}`);   // (for tools/steer.mjs and tools/where.mjs)
stage = 'no word from the page\'s server'; await serving;
const ws = new WebSocket(page.webSocketDebuggerUrl); stage = "Chrome's page does not answer";
let traceFd = 0, traceN = 0;
let id = 0, url = '', shotId = 0, exitCode = 0, pipelinesAsked = false; const timed = new Map(); const send = (method, params = {}) => ws.send(JSON.stringify({ id: ++id, method, params }));
const replies = new Map(); const ask = (method, params = {}) => new Promise((resolve) => { replies.set(id + 1, resolve); send(method, params); });   // (a call whose answer is wanted)
pageOpen = () => (ws.readyState === 1 ? ask('Runtime.evaluate', { expression: 'window.swDebugEnd ? window.swDebugEnd() : null', awaitPromise: true, returnByValue: true }) : Promise.resolve());
// The page opened, and what Chrome answers: the loader's id once the server's answer has begun, or an error. A loader's id
// is said only when the run times out; an error, no answer in 10 s and an answer after that are said at once. The page is
// not opened again: that would hide why it did not open.
let navigated = null;
const navigate = async () => {
  navigated = null; const t0 = Date.now(), secs = () => ((Date.now() - t0) / 1000).toFixed(1);
  const late = setTimeout(() => console.error('run-chrome: Page.navigate: no answer from Chrome in 10 s'), 10000);
  const answer = ask('Page.navigate', { url }); stage = OPENED;
  const { result, error } = await answer; clearTimeout(late);
  const failed = error?.message ?? result?.errorText;
  navigated = `${failed ? `error ${failed}` : `loader ${result?.loaderId}`} after ${secs()} s`;
  if (failed || Date.now() - t0 >= 10000) console.error(`run-chrome: Page.navigate: ${navigated}`);
};
const workers = [], profiled = new Map();
ws.onmessage = (e) => {
  const m = JSON.parse(e.data);
  // NET: each worker's requests too (a worker the page's worker starts as well: attached in turn)
  if (m.method === 'Target.attachedToTarget' && process.env.NET) {
    const sid = m.params.sessionId;
    ws.send(JSON.stringify({ id: ++id, sessionId: sid, method: 'Network.enable' }));
    ws.send(JSON.stringify({ id: ++id, sessionId: sid, method: 'Target.setAutoAttach', params: { autoAttach: true, waitForDebuggerOnStart: false, flatten: true } }));
  }
  if (m.method === 'Target.attachedToTarget') { live.started++; live.most = Math.max(live.most, ++live.now); }
  if (m.method === 'Target.detachedFromTarget') live.now--;
  if (m.method === 'Network.requestWillBeSent') fetched.requests++;
  if (m.method === 'Network.loadingFinished') fetched.bytes += m.params.encodedDataLength || 0;
  // CPU_PROFILE: each worker as it starts, then its profile
  if (m.method === 'Target.attachedToTarget' && process.env.CPU_PROFILE) {
    const sid = m.params.sessionId; workers.push(sid);
    ws.send(JSON.stringify({ id: ++id, sessionId: sid, method: 'Profiler.enable' }));
    ws.send(JSON.stringify({ id: ++id, sessionId: sid, method: 'Runtime.runIfWaitingForDebugger' }));
  }
  if (profiled.has(m.id) && m.result?.profile) {
    const n = profiled.get(m.id), prof = m.result.profile, f = `${process.env.CPU_PROFILE}-${n}.cpuprofile`;
    fs.writeFileSync(f, JSON.stringify(prof));
    const self = new Map(); let all = 0;
    for (const node of prof.nodes) { const k = `${node.callFrame.functionName || '(anonymous)'} ${node.callFrame.url.split('/').pop()}:${node.callFrame.lineNumber}`; self.set(k, (self.get(k) || 0) + (node.hitCount || 0)); all += node.hitCount || 0; }
    console.log(`cpu profile of worker ${n}: ${all} samples, ${f}`);
    for (const [k, v] of [...self].sort((a, b) => b[1] - a[1]).slice(0, 15)) console.log(`  ${(100 * v / all).toFixed(1).padStart(5)}%  ${k}`);
  }
  if (m.method === 'Runtime.consoleAPICalled') {
    const s = m.params.args.map((a) => a.value ?? a.description ?? '').join(' ');
    const x = s.match(/^pisco exit (-?\d+)$/);
    if (x && process.env.PIPELINES && !pipelinesAsked) { pipelinesAsked = true; ask('Runtime.evaluate', { expression: 'window.swPipelines ? window.swPipelines() : ""', returnByValue: true }).then((r) => { const t = r.result?.result?.value || ''; fs.writeFileSync(process.env.PIPELINES, t); console.log(`pipelines: ${Math.max(0, t.split("\n").length - 2)} in ${process.env.PIPELINES}`); ws.onmessage({ data: e.data }); }); return; }
    if (x && process.env.SCREENSHOT) { shotId = ++id; exitCode = +x[1]; ws.send(JSON.stringify({ id: shotId, method: 'Page.captureScreenshot', params: { format: 'png', captureBeyondViewport: true } })); }
    else if (x) done(+x[1]); else { lastLine = s.trimEnd().split('\n').at(-1); console.log(s); }
    if (inputAfter && inputAfter.test(s)) { inputAfter = null; playInput(); }
  }
  if (replies.has(m.id)) { replies.get(m.id)(m); replies.delete(m.id); }
  if (timed.has(m.id)) { if (m.result?.data) fs.writeFileSync(timed.get(m.id), Buffer.from(m.result.data, 'base64')); timed.delete(m.id); }
  if (shotId && m.id === shotId) { if (m.result?.data) fs.writeFileSync(process.env.SCREENSHOT, Buffer.from(m.result.data, 'base64')); done(exitCode); }
  if (m.method === 'Tracing.dataCollected') for (const ev of m.params.value) { fs.writeSync(traceFd, (traceN++ ? ',\n' : '') + JSON.stringify(ev)); }
  if (m.method === 'Tracing.tracingComplete') { fs.writeSync(traceFd, ']}\n'); fs.closeSync(traceFd); console.log(`trace: ${traceN} events in ${process.env.TRACE}`); }
  // the page's process is gone (out of memory, most often): said, and the run ends, rather than wait for TIMEOUT
  if (m.method === 'Inspector.targetCrashed') { console.error('the page crashed (its process ended: out of memory?)'); done(133); }
  if (m.method === 'Runtime.exceptionThrown') console.error('page exception:', m.params.exceptionDetails.exception?.description || m.params.exceptionDetails.text);
};
// INPUT: each command at its time
let inputAfter = process.env.INPUT ? new RegExp(process.env.INPUT_AFTER || '^') : null;
const playInput = () => { for (const [t, method, params] of JSON.parse(process.env.INPUT)) setTimeout(() => {
  if (method === 'Page.captureScreenshot') timed.set(id + 1, `${process.env.SHOTS || 'shot'}-input-${t}.png`);   // saved as SHOTS_AT's are
  send(method, params);
}, t * 1000); };
ws.onopen = async () => {
  send('Runtime.enable'); send('Inspector.enable');
  if (process.env.NET) { send('Network.enable'); send('Target.setAutoAttach', { autoAttach: true, waitForDebuggerOnStart: false, flatten: true }); }
  if (process.env.WORKERS) send('Target.setAutoAttach', { autoAttach: true, waitForDebuggerOnStart: false, flatten: true });
  // (answered before the page is opened: a page opened at once came without the script in 10 of 16 runs)
  if (process.env.INIT_SCRIPT) { await ask('Page.enable'); await ask('Page.addScriptToEvaluateOnNewDocument', { source: process.env.INIT_SCRIPT }); }
  if (process.env.CPU_PROFILE) {
    send('Target.setAutoAttach', { autoAttach: true, waitForDebuggerOnStart: false, flatten: true });
    const [from, to] = (process.env.CPU_PROFILE_AT || '30,60').split(',').map(Number);
    setTimeout(() => { for (const sid of workers) ws.send(JSON.stringify({ id: ++id, sessionId: sid, method: 'Profiler.start' })); console.log(`profiling ${workers.length} workers`); }, from * 1000);
    setTimeout(() => { workers.forEach((sid, n) => { profiled.set(++id, n); ws.send(JSON.stringify({ id, sessionId: sid, method: 'Profiler.stop' })); }); }, to * 1000);
  }
  url = given || replayDir && `http://127.0.0.1:${port}/browser/replay.html?cap=/files/0/${settings.map(([k, v]) => `&${k}=${encodeURIComponent(v)}`).join('')}${process.env.PAGE ? '&' + process.env.PAGE : ''}` || `http://127.0.0.1:${port}/${tree ? `play/${version}/` : 'browser/index.html'}?${tree ? `app=${encodeURIComponent(app)}&autostart=1` : image ? 'image=/files/0/' : `wasm=/files/0/${path.basename(wasm)}&exe=/files/1/${below ? `${encodeURIComponent(below.split('/').map(encodeURIComponent).join('/'))}&root=/files/1/` : path.basename(exe)}`}&args=${encodeURIComponent(asText(args))}${process.env.SW_TRACE ? `&trace=${process.env.SW_TRACE}` : ''}${capture ? '&capture=1' : ''}${settings.map(([k, v]) => `&${k}=${encodeURIComponent(v)}`).join('')}${process.env.PAGE ? '&' + process.env.PAGE : ''}`;
  navigate();
  if (process.env.TRACE) {
    const [at, len] = (process.env.TRACE_AT || '30,10').split(',').map(Number);
    setTimeout(() => { traceFd = fs.openSync(process.env.TRACE, 'w'); fs.writeSync(traceFd, '{"traceEvents":[\n');
      send('Tracing.start', { transferMode: 'ReportEvents', traceConfig: { includedCategories: ['disabled-by-default-v8.cpu_profiler', 'devtools.timeline', 'disabled-by-default-devtools.timeline', 'toplevel', 'gpu', '__metadata'] } });
      setTimeout(() => send('Tracing.end'), len * 1000); }, at * 1000);
  }
  // SHOTS_AT=<s>,<s>...: the page then, as <SHOTS (default shot)>-<s>.png
  for (const t of (process.env.SHOTS_AT || '').split(',').filter(Boolean)) setTimeout(() => { timed.set(++id, `${process.env.SHOTS || 'shot'}-${t}.png`); ws.send(JSON.stringify({ id, method: 'Page.captureScreenshot', params: { format: 'png' } })); }, +t * 1000);
  if (process.env.KEYS) setTimeout(() => send('Runtime.evaluate', { expression: `window.swKeys && window.swKeys(${process.env.KEYS})` }), 3000);
  // TAPS=<s>:<x>,<y>;...: a click at that time, at that point of the app's screen (its pixels: the canvas's own size)
  for (const tap of (process.env.TAPS || '').split(';').filter(Boolean)) {
    const [t, xy] = tap.split(':'), [x, y] = xy.split(',').map(Number);
    setTimeout(async () => {
      const r = await ask('Runtime.evaluate', { expression: `(() => { const c = document.getElementById('screen'), r = c.getBoundingClientRect(), [fw, fh] = (c.dataset.frame || c.width + 'x' + c.height).split('x').map(Number); return JSON.stringify([r.left + ${x} * r.width / fw, r.top + ${y} * r.height / fh]); })()`, returnByValue: true });
      const [cx, cy] = JSON.parse(r.result.result.value);
      for (const type of ['mousePressed', 'mouseReleased']) await ask('Input.dispatchMouseEvent', { type, x: cx, y: cy, button: 'left', clickCount: 1 });
    }, +t * 1000);
  }
  // PRESS=<s>:<key>;...: a key pressed at that time, by its name (Escape: a React Native app's Back)
  for (const p of (process.env.PRESS || '').split(';').filter(Boolean)) {
    const [t, key] = p.split(':');
    setTimeout(() => { send('Input.dispatchKeyEvent', { type: 'keyDown', key }); send('Input.dispatchKeyEvent', { type: 'keyUp', key }); }, +t * 1000);
  }
  if (process.env.TYPE) setTimeout(() => { for (const ch of process.env.TYPE.replace(/\\n/g, '\n')) {
    const key = ch === '\n' ? 'Enter' : ch, text = ch === '\n' ? '\r' : ch;
    send('Input.dispatchKeyEvent', { type: 'keyDown', key, text }); send('Input.dispatchKeyEvent', { type: 'keyUp', key });
  } }, +(process.env.TYPE_AT || 5) * 1000);
  if (process.env.RELOAD_AT) setTimeout(async () => {
    console.log('reloading the page');
    if (capture) await fetch(`http://127.0.0.1:${port}/capture/mark`, { method: 'POST', body: JSON.stringify({ label: 'reload', time: Date.now() }) }).catch(() => {});
    navigate();
    if (process.env.KEYS2) setTimeout(() => send('Runtime.evaluate', { expression: `window.swKeys && window.swKeys(${process.env.KEYS2})` }), 3000);
  }, +process.env.RELOAD_AT * 1000);
};
