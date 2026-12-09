// SPDX-License-Identifier: GPL-2.0-or-later
// tests/opfsplay.mjs [hello32 image] [doom image]: the player plays an image kept in this origin's OPFS
// (?app=<n>&from=opfs, docs/folded.md#bp5-player-from-opfs), in headless Chrome (WebGPU on SwiftShader).
//   1. hello32's and Doom's images exported for a web server (tools/web-export.mjs) into out/opfsplay/tree, served by
//      tools/serve.mjs; a page of that origin (the player's, idle) copies each image's folder into
//      pisco-build/images/<app>/<v>/ and its drive's files into pisco-build/files/sha256/, as fetched
//   2. the tree's images/ and files/ moved away, so the server has none of them: the player then plays
//      /play/<v>/?app=hello32&from=opfs (its 7 checks pass) and ?app=doom&from=opfs (its fifth frame not one colour),
//      and no request for images/ or files/ reaches the server
//   3. an app that is not in OPFS: the player ends with 125
//   4. one of hello32's files left empty in OPFS (a copy stopped part way): the player ends with 125 before it starts
// The images: the arguments, or those of hello32 and doom in the store (PISCO_HOME, default ~/.pisco), or pulled
// from the registry into out/opfsplay/home (target/release/pisco pull; PISCO names another pisco).
import { spawn, spawnSync } from 'node:child_process'; import fs from 'node:fs'; import path from 'node:path'; import os from 'node:os';
const root = path.resolve(path.dirname(new URL(import.meta.url).pathname), '..');
process.chdir(root);
const T = path.join(root, 'out/opfsplay'), tree = path.join(T, 'tree');
const version = fs.readFileSync('crates/pisco/Cargo.toml', 'utf8').match(/^version\s*=\s*"([^"]+)"/m)[1];
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));
let failed = 0;
const ok = (cond, what) => { console.log(`${cond ? 'ok  ' : 'FAIL'} ${what}`); if (!cond) failed++; return cond; };

// ---- the images ----
const store = path.join(process.env.PISCO_HOME || path.join(os.homedir(), '.pisco'), 'apps');
const images = ['hello32', 'doom'].map((app, i) => {
  if (process.argv[2 + i]) return path.resolve(process.argv[2 + i]);
  if (fs.existsSync(path.join(store, app, 'index.json'))) return path.join(store, app);
  const home = path.join(T, 'home'), at = path.join(home, 'apps', app);
  if (!fs.existsSync(path.join(at, 'index.json'))) {
    const pisco = process.env.PISCO || 'target/release/pisco';
    if (!fs.existsSync(pisco)) { console.log(`no ${app} image (pisco pull ghcr.io/yhozen/pisco/${app}:${version}), and no ${pisco} to pull it`); process.exit(0); }
    const r = spawnSync(pisco, ['pull', `ghcr.io/yhozen/pisco/${app}:${version}`], { env: { ...process.env, PISCO_HOME: home }, encoding: 'utf8' });
    if (r.status !== 0) { console.log(`no ${app} image: the pull failed: ${(r.stderr || r.stdout).trim().split('\n').at(-1)}`); process.exit(1); }
  }
  return at;
});
fs.rmSync(T + '/tree', { recursive: true, force: true }); fs.mkdirSync(tree, { recursive: true });
const ex = spawnSync(process.execPath, ['tools/web-export.mjs', tree, '--version', version, ...images], { encoding: 'utf8' });
if (ex.status !== 0) { console.log(`web-export failed: ${ex.stderr.trim()}`); process.exit(1); }

// what is copied into OPFS: each image's folder, and the files its drive.json names
const copies = [];
for (const app of ['hello32', 'doom']) {
  const dir = path.join(tree, 'images', app, version);
  const walk = (d) => fs.readdirSync(d, { withFileTypes: true }).flatMap((e) => (e.isDirectory() ? walk(path.join(d, e.name)) : [path.relative(tree, path.join(d, e.name))]));
  copies.push(...walk(dir).map((p) => ({ from: `/${p}`, to: ['pisco-build', ...p.split(path.sep)] })));
  for (const e of JSON.parse(fs.readFileSync(path.join(dir, 'drive.json'), 'utf8')).entries) if (e.sha256) copies.push({ from: `/files/sha256/${e.sha256}`, to: ['pisco-build', 'files', 'sha256', e.sha256] });
}
const unique = [...new Map(copies.map((c) => [c.to.join('/'), c])).values()];

// ---- the server (SERVE_LOG: each request) and Chrome ----
const port = 9500 + Math.floor(Math.random() * 400), dbg = port + 1000;
const requests = [];
const server = spawn(process.execPath, ['tools/serve.mjs', port, tree], { env: { ...process.env, SERVE_LOG: '1' }, stdio: ['ignore', 'ignore', 'pipe'] });
server.stderr.on('data', (d) => { for (const l of d.toString().split('\n')) { const m = l.match(/^serve: (\w+) (\S+) (\d+)/); if (m) requests.push({ path: m[2], status: +m[3] }); } });
const profile = fs.mkdtempSync(path.join(os.tmpdir(), 'pisco-opfs-'));
const chrome = spawn(process.env.CHROME || 'google-chrome', ['--headless=new', `--remote-debugging-port=${dbg}`, `--user-data-dir=${profile}`, '--no-first-run', '--no-sandbox', '--window-size=1100,720',
  '--enable-unsafe-webgpu', '--enable-features=Vulkan', '--use-vulkan=swiftshader', '--use-webgpu-adapter=swiftshader', '--enable-unsafe-swiftshader', '--use-angle=swiftshader', '--use-gl=angle',
  '--autoplay-policy=no-user-gesture-required', 'about:blank'], { stdio: 'ignore' });
const moved = [];
const end = (code) => {
  for (const [a, b] of moved) fs.renameSync(b, a);
  chrome.kill(); server.kill(); setTimeout(() => { fs.rmSync(profile, { recursive: true, force: true }); process.exit(code); }, 500);
};
setTimeout(() => { console.log('FAIL timed out'); end(1); }, +(process.env.TIMEOUT || 400) * 1000);
let targets; for (let i = 0; i < 100 && !targets; i++) { await sleep(200); try { targets = await (await fetch(`http://127.0.0.1:${dbg}/json`)).json(); } catch {} }
const ws = new WebSocket(targets.find((t) => t.type === 'page').webSocketDebuggerUrl); await new Promise((r) => { ws.onopen = r; });
let id = 0; const waiting = new Map(); let lines = [];
ws.onmessage = (e) => {
  const m = JSON.parse(e.data);
  if (waiting.has(m.id)) { waiting.get(m.id)(m); waiting.delete(m.id); }
  if (m.method === 'Runtime.consoleAPICalled') lines.push(m.params.args.map((a) => a.value ?? a.description ?? '').join(' '));
  if (m.method === 'Runtime.exceptionThrown') lines.push(`page exception: ${m.params.exceptionDetails.exception?.description || m.params.exceptionDetails.text}`);
};
const send = (method, params = {}) => new Promise((r) => { waiting.set(++id, r); ws.send(JSON.stringify({ id, method, params })); });
const evaluate = async (expression) => { const r = await send('Runtime.evaluate', { expression, awaitPromise: true, returnByValue: true }); return r.result?.result?.value ?? r.result?.exceptionDetails?.exception?.description; };
const open = async (q) => { lines = []; await send('Page.navigate', { url: `http://127.0.0.1:${port}/play/${version}/${q}` }); };
// until a console line that `pred` takes (or `ms` have passed): it, or null
const until = async (pred, ms) => { for (const t = Date.now(); Date.now() - t < ms; await sleep(100)) { const l = lines.find(pred); if (l) return l; } return null; };
await send('Runtime.enable');

// 1. the copy into OPFS, from a page of the same origin
await open('');
await until((l) => /./.test(l), 3000);
const copy = await evaluate(`(async () => {
  const t0 = performance.now(), list = ${JSON.stringify(unique)};
  const top = await navigator.storage.getDirectory();
  await top.removeEntry('pisco-build', { recursive: true }).catch(() => {});
  let bytes = 0, at = 0;
  const one = async ({ from, to }) => {
    const data = new Uint8Array(await (await fetch(from)).arrayBuffer()); bytes += data.length;
    let d = top; for (const p of to.slice(0, -1)) d = await d.getDirectoryHandle(p, { create: true });
    const w = await (await d.getFileHandle(to.at(-1), { create: true })).createWritable(); await w.write(data); await w.close();
  };
  await Promise.all(Array.from({ length: 8 }, async () => { while (at < list.length) await one(list[at++]); }));
  return JSON.stringify({ files: list.length, bytes, ms: Math.round(performance.now() - t0) });
})()`);
let c = {}; try { c = JSON.parse(copy); } catch { console.log(`the copy: ${copy}`); }
ok(c.files === unique.length, `copied into OPFS: ${c.files} files, ${((c.bytes || 0) / 1048576).toFixed(1)} MiB in ${c.ms} ms`);

// 2. the server has none of the images now
for (const d of ['images', 'files']) { const a = path.join(tree, d), b = `${a}.away`; fs.renameSync(a, b); moved.push([a, b]); }
requests.length = 0;
await open(`?app=hello32&from=opfs&autostart=1&SW_CLOCK=16667`);
let exit = await until((l) => /^pisco exit /.test(l), 120000);
const urls = (app) => lines.find((l) => l.startsWith(`image: ${app} `))?.match(/from OPFS: ([^)]*)/)?.[1] || 'no blob URLs';
const pass = lines.filter((l) => /^\[PASS\]/.test(l)).length, fail = lines.filter((l) => /^\[FAIL\]/.test(l)).length;
ok(pass === 7 && fail === 0 && exit === 'pisco exit 0', `hello32 from OPFS (${urls('hello32')}): ${pass} passed, ${fail} failed, ${exit || 'no exit'}`);
if (pass !== 7) console.log(lines.slice(-8).join('\n'));
const t0 = Date.now();
await open(`?app=doom&from=opfs&autostart=1&probe=5`);
const probe = await until((l) => /^probe frame 5: /.test(l) || /^pisco exit /.test(l), 120000), differ = +(probe?.match(/differ (\d+)/)?.[1] || 0);
ok(differ > 1000, `doom from OPFS (${urls('doom')}): ${probe ? `${probe} (${Date.now() - t0} ms after the page was opened)` : 'no fifth frame'}`);
if (differ <= 1000) console.log(lines.slice(-8).join('\n'));
const asked = requests.filter((r) => /^\/(images|files)\//.test(r.path));
ok(asked.length === 0, `no request for the images' folders while they played from OPFS${asked.length ? `: ${asked.slice(0, 3).map((r) => r.path).join(', ')}` : ''}`);

// 3. an app that is not there
await open(`?app=nothere&from=opfs&autostart=1`);
exit = await until((l) => /^pisco exit /.test(l), 30000);
ok(exit === 'pisco exit 125' && lines.some((l) => /opfs:pisco-build\/images\/nothere\/.*not found/.test(l)), `an app not in OPFS: ${exit || 'no exit'}, "${lines.find((l) => /not found/.test(l)) || ''}"`);

// 4. a file of hello32's drive emptied, as a copy stopped part way leaves it
const sizes = JSON.parse(fs.readFileSync(path.join(moved[0][1], 'hello32', version, 'drive.json'), 'utf8')).entries.filter((e) => e.sha256 && e.size > 0);
const emptied = sizes[0]?.sha256;
await evaluate(`(async () => { const d = await (await (await (await navigator.storage.getDirectory()).getDirectoryHandle('pisco-build')).getDirectoryHandle('files')).getDirectoryHandle('sha256');
  const w = await (await d.getFileHandle('${emptied}')).createWritable(); await w.close(); })()`);
await open(`?app=hello32&from=opfs&autostart=1&SW_CLOCK=16667`);
exit = await until((l) => /^pisco exit /.test(l), 30000);
ok(exit === 'pisco exit 125' && lines.some((l) => l.includes(emptied) && /do not have their size/.test(l)) && !lines.some((l) => /^\[PASS\]/.test(l)),
  `a file left empty in OPFS: ${exit || 'no exit'}, "${lines.find((l) => /do not have their size/.test(l)) || ''}"`);

console.log(failed ? `${failed} failed` : 'all passed');
end(failed ? 1 : 0);
