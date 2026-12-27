// SPDX-License-Identifier: GPL-2.0-or-later
// tests/player.mjs <tree> [doom-app] [text-app]: the player (docs/player.md) driven from a page around it, in
// headless Chrome, through every state, each message checked. <tree> is what tools/web-export.mjs wrote, with the
// images of an app that draws (doom) and of one that prints (cowsay, or another; fastfetch by default). It is
// served by tools/serve.mjs as plain files; tests/player/index.html, the page around, is served beside it.
//   1. Chrome without WebGPU: with &needs=webgpu the player says `unsupported` before a click, and nothing of the
//      image is fetched; without it, on start, after the image's three documents (index.json, manifest, config) only
//   2. Doom, with WebGPU (SwiftShader): nothing fetched before start; the click on the page around starts it, and
//      it goes through checking, fetching (what the workers read counted: its WAD), compiling, starting,
//      first-frame, running; its size; sound running; the keyboard taken by a click in the frame and given
//      back by Esc held a second; mute and volume; stop, back to idle; started again, quit from its menu: exit 0.
//      Its numbers: the click to its first picture, what it fetched, as files and as sent
//   3. a program: `args` then start, its first line, its exit; restart, the same again
//   4. a save and a crash: an image whose module saves a file then traps, made here (tools/web-export.mjs exports it);
//      and an app that is not there
//   5. the app's state (version 2): in 1 to 4, without `state=`, nothing of it fetched (web/browser/state.js,
//      web/state.mjs, npm/); with `state=1` and no bundle in the tree, `no-state` and the app runs as without. With
//      out/npm/agentfs-browser.js (tools/setup-agentfs.sh page) put into the tree, an app's save goes into the file, and a
//      snapshot asked for is answered `no-state`: no app has snapshots
//   6. the code of its own address only: a link that names a script of another one, to the player (`agentfs=`) or to
//      the builder's page (`bundle=`), fetches nothing from there
import { spawn } from 'node:child_process'; import http from 'node:http'; import fs from 'node:fs'; import path from 'node:path'; import os from 'node:os'; import crypto from 'node:crypto';
import { leave } from '../web/leave.mjs'; import { words, asText } from '../web/image.mjs';
const root = path.resolve(path.dirname(new URL(import.meta.url).pathname), '..');
const [tree, drawApp = 'doom', textApp = 'fastfetch'] = process.argv.slice(2).map((a, i) => (i === 0 ? path.resolve(a) : a));
const version = process.env.VERSION || fs.readdirSync(path.join(tree, 'play'))[0];
let failed = 0;
const ok = (cond, what) => { console.log(`${cond ? 'ok  ' : 'FAIL'} ${what}`); if (!cond) failed++; return cond; };
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));

// ---- a text of arguments as words (no browser) ----
for (const [text, want] of [['', []], ['  a  b ', ['a', 'b']], ['"C:\\my dir\\\\" x', ['C:\\my dir\\', 'x']], ['"two words" x', ['two words', 'x']], ['a"b c"d ""', ['ab cd', '']], ['C:\\dir\\ [{\\"n\\":1}]', ['C:\\dir\\', '[{"n":1}]']]])
  ok(JSON.stringify(words(text)) === JSON.stringify(want) && JSON.stringify(words(asText(want))) === JSON.stringify(want), `the arguments ${JSON.stringify(text)} are ${JSON.stringify(want)}, and back`);

// ---- an image of our own whose module saves a file, then traps (unreachable), exported into the tree ----
{
  const dir = fs.mkdtempSync(path.join(os.tmpdir(), 'pisco-crash-')), blobs = path.join(dir, 'blobs/sha256'); fs.mkdirSync(blobs, { recursive: true });
  const put = (data) => { const h = crypto.createHash('sha256').update(data).digest('hex'); fs.writeFileSync(path.join(blobs, h), data); return { digest: `sha256:${h}`, size: data.length }; };
  // (module (import "env" "memory" (memory 1 65536 shared)) (import "host" "store_save" (func (param i32 i32 i32 i32)))
  //   (func (export "_start") (call 0 (i32.const 0) (i32.const 8) (i32.const 8) (i32.const 4)) unreachable) (data (i32.const 0) "test.savPSCO"))
  const leb = (n) => { const o = []; do { let b = n & 0x7f; n >>>= 7; if (n) b |= 0x80; o.push(b); } while (n); return o; };
  const str = (t) => [...leb(t.length), ...Buffer.from(t)], vec = (items) => [...leb(items.length), ...items.flat()], sec = (id, b) => [id, ...leb(b.length), ...b];
  const body = [0, 0x41, 0, 0x41, 8, 0x41, 8, 0x41, 4, 0x10, 0, 0x00, 0x0b];
  const wasm = Buffer.from([0, 0x61, 0x73, 0x6d, 1, 0, 0, 0, ...sec(1, vec([[0x60, 0, 0], [0x60, 4, 0x7f, 0x7f, 0x7f, 0x7f, 0]])),
    ...sec(2, vec([[...str('env'), ...str('memory'), 2, 3, 1, ...leb(65536)], [...str('host'), ...str('store_save'), 0, 1]])), ...sec(3, vec([[0]])),
    ...sec(7, vec([[...str('_start'), 0, 1]])), ...sec(10, vec([[...leb(body.length), ...body]])), ...sec(11, vec([[0, 0x41, 0, 0x0b, ...str('test.savPSCO')]]))]);
  const config = { schema: 1, name: 'crash', about: { display_name: null, version: null, revision: null }, platform: 'linux-x64', base: 'base/linux-x64:1', architecture: 'amd64', os: 'linux',
    abi: 'pisco.host/0', run: { exe: '/usr/bin/crash', args: [], display: null, initrd: null, cmdline: null } };
  const layer = Buffer.alloc(1024), c = put(Buffer.from(JSON.stringify(config))), m = put(wasm), l = put(layer);
  const manifest = put(Buffer.from(JSON.stringify({ schemaVersion: 2, mediaType: 'application/vnd.oci.image.manifest.v1+json', artifactType: 'application/vnd.pisco.app.v1',
    config: { mediaType: 'application/vnd.pisco.app.config.v1+json', ...c },
    layers: [{ mediaType: 'application/vnd.pisco.layer.v1.tar', ...l, annotations: { 'org.pisco.layer.role': 'app' } }, { mediaType: 'application/vnd.pisco.module.v1.wasm', ...m, annotations: { 'org.pisco.layer.role': 'module' } }] })));
  fs.writeFileSync(path.join(dir, 'oci-layout'), '{"imageLayoutVersion":"1.0.0"}');
  fs.writeFileSync(path.join(dir, 'index.json'), JSON.stringify({ schemaVersion: 2, mediaType: 'application/vnd.oci.image.index.v1+json', manifests: [{ mediaType: 'application/vnd.oci.image.manifest.v1+json', ...manifest, annotations: { 'org.opencontainers.image.ref.name': 'crash' } }] }));
  const r = spawn(process.execPath, [path.join(root, 'tools/web-export.mjs'), tree, '--version', version, '--no-player', dir], { stdio: 'ignore' });
  await new Promise((res) => r.on('close', res)); fs.rmSync(dir, { recursive: true, force: true });
}

// ---- the server (its log: every request) and Chrome, driven through the DevTools protocol ----
const port = 9000 + Math.floor(Math.random() * 500);
const requests = [];
const server = spawn(process.execPath, [path.join(root, 'tools/serve.mjs'), port, tree, path.join(root, 'tests/player')], { env: { ...process.env, SERVE_LOG: '1' }, stdio: ['ignore', 'inherit', 'pipe'] });
server.stderr.on('data', (d) => { for (const l of d.toString().split('\n')) { const m = l.match(/^serve: (\w+) (\S+) (\d+) (.*)$/); if (m) requests.push({ path: m[2], status: +m[3], sent: m[4] }); } });
const gpuFlags = ['--enable-unsafe-webgpu', '--enable-features=Vulkan', '--use-vulkan=swiftshader', '--use-webgpu-adapter=swiftshader', '--enable-unsafe-swiftshader', '--use-angle=swiftshader', '--use-gl=angle'];
async function chrome(flags) {
  const dbg = port + 1000 + Math.floor(Math.random() * 400), profile = fs.mkdtempSync(path.join(os.tmpdir(), 'pisco-player-'));
  const p = spawn(process.env.CHROME || 'google-chrome', ['--headless=new', `--remote-debugging-port=${dbg}`, `--user-data-dir=${profile}`, '--no-first-run', '--no-sandbox', '--window-size=900,700', ...flags, 'about:blank'], { stdio: 'ignore' });
  let targets; for (let i = 0; i < 100 && !targets; i++) { await sleep(200); try { targets = await (await fetch(`http://127.0.0.1:${dbg}/json`)).json(); } catch {} }
  const ws = new WebSocket(targets.find((t) => t.type === 'page').webSocketDebuggerUrl); await new Promise((r) => { ws.onopen = r; });
  let id = 0; const waiting = new Map();
  ws.onmessage = (e) => { const m = JSON.parse(e.data); if (waiting.has(m.id)) { waiting.get(m.id)(m); waiting.delete(m.id); } if (m.method === 'Runtime.exceptionThrown') console.log(`page exception: ${m.params.exceptionDetails.exception?.description || m.params.exceptionDetails.text}`); };
  const send = (method, params = {}) => new Promise((r) => { waiting.set(++id, r); ws.send(JSON.stringify({ id, method, params })); });
  const evaluate = async (expression) => (await send('Runtime.evaluate', { expression, awaitPromise: true, returnByValue: true })).result?.result?.value;
  await send('Runtime.enable');
  return {
    evaluate, send,
    open: async (q) => { await send('Page.navigate', { url: `http://127.0.0.1:${port}/files/0/index.html?v=${version}&${q}` }); await sleep(300); },
    got: async () => (await evaluate('JSON.stringify(window.got || [])').then((s) => JSON.parse(s || '[]'))),
    // until a message that `pred` takes has come (or `ms` have passed): it, or null
    // (from: only the messages after the first `from`)
    until: async (pred, ms = 30000, from = 0) => { for (const t = Date.now(); Date.now() - t < ms; await sleep(100)) { const m = (await this_got()).slice(from).find(pred); if (m) return m; } return null; },
    click: async (x, y) => { for (const type of ['mousePressed', 'mouseReleased']) await send('Input.dispatchMouseEvent', { type, x, y, button: 'left', clickCount: 1 }); },
    key: async (type, key = 'Escape', code = 'Escape') => send('Input.dispatchKeyEvent', { type, key, code, windowsVirtualKeyCode: 27 }),
    close: () => { p.kill(); setTimeout(() => fs.rmSync(profile, { recursive: true, force: true }), 500); },
  };
  async function this_got() { const s = await evaluate('JSON.stringify(window.got || [])'); return JSON.parse(s || '[]'); }
}
const fetchedOf = (from) => requests.slice(from).filter((r) => r.path.startsWith('/images/') || r.path.startsWith('/files/sha256/'));
const types = (list) => list.map((m) => (m.type === 'state' ? `state:${m.state}` : m.type));
const timeout = setTimeout(() => { console.log('FAIL timed out'); process.exit(1); }, process.env.STATE_IMAGE ? 480000 : 240000);

// 1. without WebGPU
{
  const c = await chrome(['--disable-features=WebGPU', '--disable-gpu']);
  let from = requests.length;
  await c.open(`app=${drawApp}&more=needs%3Dwebgpu`);
  const u = await c.until((m) => m.type === 'unsupported', 8000);
  ok(u?.what === 'webgpu', `no WebGPU, the page around said it draws: unsupported (${u?.what}) before a click: "${u?.message}"`);
  ok(fetchedOf(from).length === 0, `  and nothing of the image fetched (${fetchedOf(from).length} requests)`);
  from = requests.length;
  await c.open(`app=${drawApp}`);
  await c.until((m) => m.type === 'state' && m.state === 'idle', 8000);
  ok(fetchedOf(from).length === 0, `no WebGPU, not told: nothing fetched before start`);
  await c.evaluate(`send({ type: 'start' })`);
  const u2 = await c.until((m) => m.type === 'unsupported', 8000); await sleep(500);
  const docs = fetchedOf(from).map((r) => r.path.replace(/^\/images\/[^/]+\/[^/]+\//, '').replace(/[0-9a-f]{64}/, '<d>'));
  ok(u2?.what === 'webgpu' && docs.length === 3 && docs.every((d) => d === 'index.json' || d === 'blobs/sha256/<d>'), `  on start: unsupported (${u2?.what}) after ${docs.join(', ')} only, ${fetchedOf(from).reduce((n, r) => n + parseInt(r.sent), 0)} bytes`);
  c.close();
}

// 2. an app that draws
const c = await chrome(gpuFlags);
{
  const from = requests.length;
  await c.open(`app=${drawApp}`);
  const idle = await c.until((m) => m.type === 'state' && m.state === 'idle', 8000), ready = (await c.got()).find((m) => m.type === 'ready');
  ok(ready?.version === version && idle, `ready (version ${ready?.version}), idle`);
  await sleep(1000);
  ok(fetchedOf(from).length === 0, `nothing fetched before start (${fetchedOf(from).length} requests)`);
  const go = JSON.parse(await c.evaluate(`JSON.stringify(document.getElementById('go').getBoundingClientRect())`));
  const clicked = Date.now(); await c.click(go.x + go.width / 2, go.y + go.height / 2);
  const ff = await c.until((m) => m.type === 'first-frame', 60000);
  const wall = Date.now() - clicked;
  await sleep(1500);
  const got = await c.got(), seq = types(got).filter((t, i, a) => t !== a[i - 1]);
  const order = ['state:checking', 'state:fetching', 'state:compiling', 'state:starting', 'first-frame', 'state:running'];
  ok(order.every((t, i) => seq.indexOf(t) >= 0 && (i === 0 || seq.indexOf(t) > seq.indexOf(order[i - 1]))), `the click on the page around: ${seq.filter((t) => order.includes(t)).join(' > ')}`);
  const fetching = got.filter((m) => m.type === 'state' && m.bytes !== undefined), last = fetching.at(-1);
  ok(last && last.total > 0 && last.bytes >= 0.9 * last.total, `fetching counted ${(last?.bytes / 1e6).toFixed(1)} MB of ${(last?.total / 1e6).toFixed(1)} MB (the workers' reads among them), ${fetching.length} state messages`);
  const size = got.find((m) => m.type === 'size'), sound = got.filter((m) => m.type === 'sound').at(-1);
  ok(size?.width > 0 && size?.height > 0, `size: ${size?.kind} ${size?.width}x${size?.height}`);
  ok(sound?.state === 'running', `sound: ${sound?.state} (the click was on the page around, the frame allow="autoplay")`);
  const sent = fetchedOf(from).reduce((n, r) => n + parseInt(r.sent), 0), files = fetchedOf(from).reduce((n, r) => n + parseInt(r.sent.match(/\((\d+)\)/)?.[1] || r.sent), 0);
  const at = (st) => got.find((m) => m.type === 'state' && m.state === st)?.at, t0 = at('checking');
  console.log(`     ${drawApp}: fetching at ${at('fetching') - t0} ms, compiling at ${at('compiling') - t0}, starting at ${at('starting') - t0}, its first picture at ${ff?.at - t0} (as the page around saw them)`);
  console.log(`     ${drawApp}: first picture ${ff?.ms} ms after start (${wall} ms from the click, as the driver saw it); fetched ${(files / 1e6).toFixed(1)} MB as files, ${(sent / 1e6).toFixed(1)} MB sent`);
  // the keyboard: a click in the frame gives it the keyboard; Esc held a second gives it back
  await c.click(320, 200);
  const cap = await c.until((m) => m.type === 'keyboard' && m.captured, 5000);
  ok(cap, `keyboard: captured once the frame has the focus`);
  await c.key('keyDown'); await sleep(300); await c.key('keyUp'); await sleep(1200);
  ok(!(await c.got()).some((m) => m.type === 'keyboard' && !m.captured), `  a short Esc is the app's: the keyboard stays`);
  await c.key('keyDown'); await sleep(1300); await c.key('keyUp');
  const rel = await c.until((m) => m.type === 'keyboard' && !m.captured, 3000);
  ok(rel?.why === 'esc', `  Esc held a second: released (${rel?.why})`);
  await c.evaluate(`send({ type: 'mute' })`); const mu = await c.until((m) => m.type === 'sound' && m.muted, 3000);
  await c.evaluate(`send({ type: 'volume', volume: 0.5 })`); const vo = await c.until((m) => m.type === 'sound' && m.volume === 0.5, 3000);
  ok(mu && vo, `mute and volume: muted ${mu?.muted}, volume ${vo?.volume}`);
  const n = (await c.got()).length;
  await c.evaluate(`send({ type: 'stop' })`);
  const back = await c.until((m) => m.type === 'state' && m.state === 'idle', 10000, n);
  ok(back, `stop: back to idle (the player loaded again)`);
  // a second start: the server has compressed every file once, and the browser keeps what never changes
  const m = (await c.got()).length, before = requests.length;
  await c.evaluate(`send({ type: 'start' })`);
  const ff2 = await c.until((x) => x.type === 'first-frame', 60000, m);
  ok(ff2, `${drawApp} again: first picture ${ff2?.ms} ms after start, ${fetchedOf(before).length} requests for the image's files (the rest from the browser's cache)`);
  // Doom quit from its menu on this fresh start (no Esc test before it): an app that draws ends by itself, `exit` 0
  if (drawApp === 'doom') {
    await c.click(320, 200); await sleep(500);
    for (const [key, code, vk] of [['Escape', 'Escape', 27], ['ArrowUp', 'ArrowUp', 38], ['Enter', 'Enter', 13], ['y', 'KeyY', 89]]) {
      await c.send('Input.dispatchKeyEvent', { type: 'keyDown', key, code, windowsVirtualKeyCode: vk }); await sleep(150);
      await c.send('Input.dispatchKeyEvent', { type: 'keyUp', key, code, windowsVirtualKeyCode: vk }); await sleep(700);
    }
    const end = await c.until((x) => x.type === 'exit' || x.type === 'crash', 15000, m);
    ok(end?.type === 'exit' && end.code === 0, `doom quit from its menu (Esc, Up, Enter, Y): ${end?.type} ${end?.code} after ${end?.ms} ms`);
  }
}

// 3. a program: args, its first line, its exit; restart
{
  await c.open(`app=${textApp}`);
  await c.until((m) => m.type === 'state' && m.state === 'idle', 8000);
  await c.evaluate(`send({ type: 'args', args: ${textApp === 'cowsay' ? `['moo', 'from', 'the', 'page']` : '[]'} }); send({ type: 'start' })`);
  const first = await c.until((m) => m.type === 'first-frame', 60000), exit = await c.until((m) => m.type === 'exit' || m.type === 'crash', 60000);
  // (the terminal is drawn on the next animation frame: its text is waited for)
  let text = ''; for (let i = 0; i < 30 && !(text || '').includes('moo from the page'); i++) { text = await c.evaluate(`document.getElementById('player').contentDocument.getElementById('out').textContent`); if (textApp !== 'cowsay') break; await sleep(100); }
  ok(first?.line !== undefined && exit?.type === 'exit' && exit.code === 0, `${textApp}: first line at ${first?.ms} ms ("${first?.line?.replace(/\x1b\[[0-9;?]*[A-Za-z]/g, '').trim().slice(0, 40)}"), exit ${exit?.code} at ${exit?.ms} ms`);
  if (textApp === 'cowsay') ok(/moo from the page/.test(text), `  its arguments were the page's: "moo from the page" printed`);
  const n = (await c.got()).length;
  await c.evaluate(`send({ type: 'restart' })`);
  for (let i = 0; i < 300 && (await c.got()).slice(n).filter((m) => m.type === 'exit').length === 0; i++) await sleep(200);
  const again = (await c.got()).slice(n);
  ok(again.some((m) => m.type === 'ready') && again.some((m) => m.type === 'first-frame') && again.some((m) => m.type === 'exit' && m.code === 0), `restart: ready, ${types(again).filter((t, i, a) => t !== a[i - 1] && !t.startsWith('size')).join(' > ')}`);
}

// 4. crashes
{
  await c.open(`app=crash&more=autostart%3D1`);
  const cr = await c.until((m) => m.type === 'crash' || m.type === 'exit', 30000);
  const save = (await c.got()).find((m) => m.type === 'save');
  ok(save?.name === 'test.sav' && save.bytes === 4 && save.where === 'opfs', `a save: ${save?.name}, ${save?.bytes} bytes, in ${save?.where}`);
  ok(cr?.type === 'crash' && cr.code === 123 && /unreachable/.test(cr.line) && /pisco/.test(cr.report), `then traps: crash, code ${cr?.code}, "${cr?.line}", a report of ${cr?.report?.split('\n').length} lines`);
  await c.open(`app=not-an-app&more=autostart%3D1`);
  const no = await c.until((m) => m.type === 'crash' || m.type === 'exit', 30000);
  ok(no?.type === 'crash' && no.code === 125, `an app that is not there: crash, code ${no?.code}, "${no?.line}"`);
}
// 5. the app's state
{
  const state = requests.filter((r) => /\/npm\/|\/browser\/state\.js$|\/state\.mjs$/.test(r.path));
  ok(state.length === 0, `without state=: nothing of it fetched in 1 to 4 (${state.length} requests${state.length ? `: ${state[0].path}` : ''})`);
  const bundle = path.join(tree, 'play', version, 'npm/agentfs-browser.js'), had = fs.existsSync(bundle);
  if (!had) {
    await c.open(`app=${textApp}&more=${encodeURIComponent('state=1&autostart=1')}`);
    const no = await c.until((m) => m.type === 'no-state', 30000), exit = await c.until((m) => m.type === 'exit' || m.type === 'crash', 60000);
    ok(no?.player === 2 && /not served/.test(no.why) && exit?.type === 'exit' && exit.code === 0, `state=1, no bundle in the tree: no-state ("${no?.why?.replace(/ \(.*/, '')}"), ${textApp} ran as without: ${exit?.type} ${exit?.code}`);
  }
  const made = path.join(root, 'out/npm/agentfs-browser.js');
  if (!had && !fs.existsSync(made)) console.log('     an app\'s save in its state file: not checked (no out/npm/agentfs-browser.js: tools/setup-agentfs.sh page)');
  else {
    if (!had) { fs.mkdirSync(path.dirname(bundle), { recursive: true }); fs.copyFileSync(made, bundle); }
    // its save in the file, not in OPFS's folder
    await c.open(`app=crash&more=${encodeURIComponent('state=1&autostart=1')}`);
    const sv = await c.until((m) => m.type === 'save', 30000);
    ok(sv?.player === 2 && sv.where === 'state' && sv.name === 'test.sav', `crash, state=1: its save ${sv?.name} in ${sv?.where} (the file, not OPFS's folder)`);
    for (const type of ['snapshot', 'snapshots', 'restore']) {
      const n = (await c.got()).length; await c.evaluate(`send({ player: 2, type: '${type}' })`);
      const no = await c.until((m) => m.type === 'no-state', 10000, n);
      ok(no?.asked === type && /no app has snapshots/.test(no.why), `  ${type}: no-state ("${no?.why}")`);
    }
  }
}
// 6. another address, which lets any page read it and counts what it is asked
{
  const asked = [], other = http.createServer((q, r) => { asked.push(q.url); r.writeHead(200, { 'Content-Type': q.url.endsWith('.json') ? 'application/json' : 'text/javascript', 'Access-Control-Allow-Origin': '*', 'Cross-Origin-Resource-Policy': 'cross-origin' }); r.end(q.url.endsWith('.json') ? '{"apps":[]}' : 'export {}'); });
  await new Promise((r) => other.listen(0, '127.0.0.1', r)); const at = `http://127.0.0.1:${other.address().port}`;
  await c.open(`app=${textApp}&more=${encodeURIComponent(`state=1&autostart=1&agentfs=${encodeURIComponent(`${at}/x.js`)}`)}`);
  const end = await c.until((m) => m.type === 'exit' || m.type === 'crash', 60000);
  ok(end?.type === 'exit' && !asked.length, `state=1&agentfs=<another address>: ${end?.type}, ${asked.length} requests there`);
  const before = requests.length;
  await c.send('Page.navigate', { url: `http://127.0.0.1:${port}/play/${version}/builder/index.html?auto=1&bundle=${encodeURIComponent(`${at}/builder.json`)}` });
  const own = () => requests.slice(before).some((r) => r.path.endsWith('/builder.json')); for (let i = 0; i < 100 && !own() && !asked.length; i++) await sleep(100);
  ok(own() && !asked.length, `the builder's page with bundle=<another address>: its own builder.json asked for, ${asked.length} requests there`);
  other.close();
}
c.close(); server.kill(); clearTimeout(timeout);
console.log(failed ? `${failed} failed` : 'every state and message as docs/player.md says');
leave(failed ? 1 : 0);
