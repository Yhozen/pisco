// SPDX-License-Identifier: GPL-2.0-or-later
// tests/sync-page.mjs <dir> <url>: the page's side of a state file's sync (web/state.mjs on Turso's sync-wasm, the bundle
// out/npm/agentfs-sync-browser.js), in headless Chrome, against the sync server tests/sync.mjs has filled. The page's
// replica (OPFS) pulls the database, goes on from its newest branch (every chunk checked against its hash), snapshots
// with 2 chunks changed and pushes; then a replica in Node pulls and must find the page's snapshot as the newest
// branch, its parent the one the page went on from, its chunks as the page wrote them. With a third argument, a plain
// .db (tools/state.mjs export): the page puts it in OPFS, opens it with Turso's plain wasm build (no sync), and goes
// on from its newest branch, every chunk checked against its hash.
import fs from 'node:fs'; import path from 'node:path'; import os from 'node:os'; import { spawn } from 'node:child_process';
const [dir, url, plainDb] = process.argv.slice(2).map((x, i) => (i === 1 ? x : x && path.resolve(x)));
const root = path.resolve(path.dirname(new URL(import.meta.url).pathname), '..');
const fail = (s) => { console.log(`FAIL ${s}`); finish(1); };
fs.mkdirSync(dir, { recursive: true });
fs.writeFileSync(path.join(dir, 'page.html'), `<!doctype html><meta charset=utf-8><script type=module>
import { AgentFS, connect } from '/npm/agentfs-sync-browser.js';
import { forAgentFS, listBranches, loadSnapshot, saveSnapshot, sha256, claimLease } from '/state.mjs';
import { plainBytes, importBytes } from '/browser/state.js';
try {
  const db = await connect({ path: 'pisco-sync-test.db', url: ${JSON.stringify(url)}, clientName: 'pisco-page' });
  await db.pull();
  const afs = await AgentFS.openWith(forAgentFS(db)), from = { id: (await claimLease(afs, 'page-test')).head };   // (the machine hops here)
  const got = await loadSnapshot(afs, from.id);
  for (const [i, d] of got.chunks) if ((await sha256(d)) !== got.manifest.chunks.find((c) => c[0] === i)[1]) throw new Error('chunk ' + i + ' is not its hash');
  const chunks = got.chunks.map(([index, data]) => ({ index, data: index < 2 ? data.map((x) => x ^ 0x5a) : data }));
  const id = await saveSnapshot(afs, { pc: 0x3000, pages: got.manifest.pages, chunks, parent: from.id, host: 'headless Chrome', image: { digest: 'sha256:test', name: 'test' } }, { device: 'page-test' });
  const before = (await db.stats()).networkSentBytes; await db.push();
  const sent = (await db.stats()).networkSentBytes - before, received = (await db.stats()).networkReceivedBytes;
  // the replica out as a plain .db (the panel's ⬇ .db), kept by the server; then into a new replica of another database
  await db.checkpoint(); await db.close();
  const opfs = await navigator.storage.getDirectory(), raw = new Uint8Array(await (await (await opfs.getFileHandle('pisco-sync-test.db')).getFile()).arrayBuffer());
  const plain = await plainBytes(raw);
  if (!(await fetch('/state/page-export.db', { method: 'PUT', body: plain })).ok) throw new Error('the server did not keep the export');
  const back = await connect({ path: 'pisco-sync-back.db', url: ${JSON.stringify(url.replace(/[^/]+$/, 'pageback'))}, clientName: 'pisco-page' });
  await importBytes(await AgentFS.openWith(forAgentFS(back)), plain); await back.push();
  console.log('DONE ' + JSON.stringify({ from: from.id, id, chunks: got.chunks.length, sent, received, plain: plain.length, hashes: await Promise.all(chunks.map((c) => sha256(c.data))) }));
} catch (e) { console.log('ERROR ' + (e.stack || e.message)); }
</script>`);
if (plainDb) fs.copyFileSync(plainDb, path.join(dir, 'export.db'));
fs.writeFileSync(path.join(dir, 'plain.html'), `<!doctype html><meta charset=utf-8><script type=module>
import { AgentFS, connect } from '/npm/agentfs-browser.js';
import { listBranches, loadSnapshot, sha256 } from '/state.mjs';
try {
  const opfs = await navigator.storage.getDirectory(), bytes = new Uint8Array(await (await fetch('export.db')).arrayBuffer());
  const w = await (await opfs.getFileHandle('pisco-export.db', { create: true })).createWritable(); await w.write(bytes); await w.close();
  const afs = await AgentFS.openWith(await connect('pisco-export.db')), branches = await listBranches(afs), got = await loadSnapshot(afs);
  for (const [i, d] of got.chunks) if ((await sha256(d)) !== got.manifest.chunks.find((c) => c[0] === i)[1]) throw new Error('chunk ' + i + ' is not its hash');
  console.log('DONE ' + JSON.stringify({ size: bytes.length, branches: branches.length, id: got.manifest.id, chunks: got.chunks.length }));
} catch (e) { console.log('ERROR ' + (e.stack || e.message)); }
</script>`);
const port = 9000 + Math.floor(Math.random() * 500), dbg = port + 1000;
const server = spawn(process.execPath, [path.join(root, 'tools/serve.mjs'), port, path.join(root, 'web'), dir, '--states', path.join(dir, 'states')], { stdio: 'ignore' });
const profile = fs.mkdtempSync(path.join(os.tmpdir(), 'pisco-sync-'));
const chrome = spawn('google-chrome', ['--headless=new', `--remote-debugging-port=${dbg}`, `--user-data-dir=${profile}`, '--no-first-run', '--no-sandbox', 'about:blank'], { stdio: 'ignore' });
function finish(code) { chrome.kill(); server.kill(); try { fs.rmSync(profile, { recursive: true, force: true }); } catch {} process.exit(code); }
setTimeout(() => fail('the page did not finish in 120 s'), 120000);
let targets; for (let i = 0; i < 100 && !targets; i++) { await new Promise((r) => setTimeout(r, 200)); try { targets = await (await fetch(`http://127.0.0.1:${dbg}/json`)).json(); } catch {} }
const ws = new WebSocket(targets.find((t) => t.type === 'page').webSocketDebuggerUrl);
const load = (page) => new Promise((resolve) => {
  ws.onmessage = (e) => {
    const m = JSON.parse(e.data);
    if (m.method === 'Runtime.exceptionThrown') fail(`the page: ${m.params.exceptionDetails.exception?.description || m.params.exceptionDetails.text}`);
    if (m.method !== 'Runtime.consoleAPICalled') return;
    const s = m.params.args.map((a) => a.value ?? a.description ?? '').join(' ');
    if (s.startsWith('DONE ')) resolve(JSON.parse(s.slice(5))); else if (s.startsWith('ERROR ')) fail(`the page: ${s.slice(6)}`);
  };
  ws.send(JSON.stringify({ id: 2, method: 'Page.navigate', params: { url: `http://127.0.0.1:${port}/files/0/${page}` } }));
});
await new Promise((r) => { ws.onopen = r; }); ws.send(JSON.stringify({ id: 1, method: 'Runtime.enable' }));
const result = await load('page.html');
console.log(`the page: pulled ${(result.received / 1024).toFixed(0)} KiB, went on from ${result.from} (${result.chunks} chunks, each its hash), snapshot ${result.id} pushed: ${(result.sent / 1024).toFixed(0)} KiB`);

const npm = process.env.PISCO_NPM || new URL('../out/npm/node_modules/', import.meta.url).href;
const { connect } = await import(npm + '@tursodatabase/sync/dist/promise.js');
const { AgentFS } = await import(npm + 'agentfs-sdk/dist/index_node.js');
const st = await import('../web/state.mjs');
st.useBuffer((u8) => Buffer.from(u8.buffer, u8.byteOffset, u8.length));
fs.rmSync(path.join(dir, 'node'), { recursive: true, force: true }); fs.mkdirSync(path.join(dir, 'node'));
const db = await connect({ path: path.join(dir, 'node/c.db'), url, clientName: 'c' }), afs = await AgentFS.openWith(st.forAgentFS(db));
const newest = (await st.listBranches(afs))[0];
if (newest?.id !== result.id || newest.parent !== result.from) fail(`Node's newest branch is ${newest?.id} (parent ${newest?.parent}), not the page's ${result.id} (parent ${result.from})`);
const { chunks } = await st.loadSnapshot(afs, result.id);
for (const [k, [i, d]] of chunks.entries()) if ((await st.sha256(d)) !== result.hashes[k]) fail(`the page's chunk ${i} reached Node otherwise`);
console.log(`Node pulled the page's snapshot: the newest branch, gone on from ${result.from}, its ${chunks.length} chunks as the page wrote them`);
await db.close();
// the page's plain export: no sync tables, and its snapshot there; and the replica the page imported it into
const exp = await AgentFS.open({ path: path.join(dir, 'states/page-export.db') });
const left = await (exp.getDatabase().prepare("SELECT name FROM sqlite_master WHERE name LIKE 'turso_%'")).all();
if (left.length) fail(`the page's export keeps ${left.map((r) => r.name).join(', ')}`);
if (!(await st.listSnapshots(exp)).some((x) => x.id === result.id)) fail(`the page's export lacks its snapshot ${result.id}`);
await exp.close();
const back = await connect({ path: path.join(dir, 'node/back.db'), url: url.replace(/[^/]+$/, 'pageback'), clientName: 'c' }), bafs = await AgentFS.openWith(st.forAgentFS(back));
if ((await st.listBranches(bafs))[0]?.id !== result.id) fail(`the replica the page imported its export into does not have ${result.id} as its newest branch`);
await back.close();
console.log(`the page's replica exported as a plain .db (${(result.plain / 1024).toFixed(0)} KiB, no sync tables), imported by the page into a new replica, pulled by Node`);
if (plainDb) {
  const p = await load('plain.html');
  console.log(`the plain export (${(p.size / 1024).toFixed(0)} KiB) opened in the page's OPFS without sync: ${p.branches} branch${p.branches === 1 ? '' : 'es'}, gone on from ${p.id} (${p.chunks} chunks, each its hash)`);
}
finish(0);
