// SPDX-License-Identifier: GPL-2.0-or-later
// An app's state in the page (web/state.mjs): an AgentFS database in OPFS, through agentfs-sdk on Turso's wasm build
// (bundled into /npm/agentfs-browser.js by tools/setup-agentfs.sh). A machine's snapshots are in it, and an app's saves
// (what rt/vfs.c's store keeps: S:\, a desktop app's own folder) in /saves/<the app's name>/; an app that is not a
// machine has the file's saves, and moving it, only. For a machine, the panel it adds says which file it is, how big,
// what it holds (its snapshots as a tree, by their parents; its branches) and what this run did; it takes a snapshot,
// goes on from any snapshot or starts over, pushes the file to the server or pulls one from it (tools/serve.mjs
// --states: Node's runs read and write the same files), downloads it, opens one (or one dropped on the page: what it
// is is shown first, and a file of another image is refused), and teleports the machine: a link and its QR code that,
// opened anywhere, go on from the same moment, while this page stops and says where the machine went (teleport.js).
// A timeline at the bottom scrubs through the snapshots and forks one into a new tab (timeline.js).
// Options: &state=<name> (the file: pisco-<name>.db; &state=1 or, for a machine, none: the app's name; &state=0: none;
//          an app that is not a machine keeps its saves in OPFS's folder unless &state is given), &fresh=1, &at=<snapshot id>,
//          &pull=1 (the server's file first), &state_url=<a state file's URL> (that file first, in place of this
//          browser's, which is kept as <file>.previous: a link that resumes a fixed snapshot), &room=<id> (a teleport's:
//          teleport.js), &autosave=<seconds> (a snapshot that often while the page is seen, and when it is hidden;
//          default 15, 0: none; the newest &autosave_keep=<n> autosaves are kept, 30 by default), &snapshot_on=<text> (a
//          snapshot when the console prints it, then &push=1 pushes it; &push=1 for an app that is not a machine: the
//          file pushed when it ends),
//          &turso=<a database's URL on a Turso sync server or in Turso's cloud> (the file, pisco-<name>.<the URL's
//          hash>.db, is its replica: pulled when the page opens, pushed after each snapshot or save; for the cloud its token is
//          asked once and kept in localStorage, or given as &turso_token=, a server of this machine (http://) needs none).
//          &pull, &state_url, &fresh and &at are taken once: the address bar drops them, so a reload goes on from the
//          newest snapshot in OPFS
import { saveSnapshot, pruneSnapshots, ChunkCache, loadSnapshot, listSnapshots, listBranches, noteRestore, readJSON, readSaves, writeSave, removeSave, forAgentFS, sha256, importState, stripSync, snapshotTree, leaseOf, claimLease, fork, whereNow, heads, syncUrl } from '../state.mjs';
import { startTeleport } from './teleport.js';
import { startTimeline } from './timeline.js';
import { el, MiB, MB, ms, when } from './ui.js';

// A replica stays portable (docs/research/state-sync.md): what leaves the page is a plain file, sync's tables dropped,
// and a plain file that comes in is imported into the replica, never put in its place (sync would replace it with the
// server's). Both on a scratch file in OPFS, opened with Turso's plain wasm build
async function onScratch(bytes, fn, wal = null) {
  const opfs = await navigator.storage.getDirectory(), name = `pisco-scratch-${Date.now()}-${Math.random().toString(36).slice(2, 6)}.db`;
  for (const [f, b] of [[name, bytes], [`${name}-wal`, wal]]) if (b) { const w = await (await opfs.getFileHandle(f, { create: true })).createWritable(); await w.write(b); await w.close(); }
  const lib = await import('/npm/agentfs-browser.js'), db = await lib.connect(name);
  try { const r = await fn(await lib.AgentFS.openWith(db), db); await db.exec('PRAGMA wal_checkpoint(TRUNCATE)'); await db.close(); return r === undefined ? new Uint8Array(await (await (await opfs.getFileHandle(name)).getFile()).arrayBuffer()) : r; }
  finally { for (const f of [name, `${name}-wal`]) await opfs.removeEntry(f).catch(() => {}); }
}
// a replica's file whole -> a plain .db
export const plainBytes = (bytes) => onScratch(bytes, async (afs, db) => { await stripSync(db); });
// a plain .db's snapshots, heads and log, into a state (a replica: push after)
export const importBytes = (afs, bytes, log) => onScratch(bytes, async (from) => { await importState(afs, from, { log }); });
// what a state file is: its image, its snapshots, its newest branch, an app's saves in it
async function describe(afs, app = null) {
  const image = await readJSON(afs, '/machine/image.json'), list = await listSnapshots(afs), branches = await listBranches(afs).catch(() => []);
  return { image, list, branches, last: branches[0] || list.at(-1) || null, saves: app ? await readSaves(afs, app, { data: false }) : [] };
}

const css = `#state{position:fixed;top:.5em;right:.5em;width:31em;max-height:calc(100vh - 5em);overflow:auto;background:#1c1c24f2;border:1px solid #445;border-radius:6px;padding:.6em .8em;font:12px/1.45 system-ui,sans-serif;color:#ccd;z-index:9}
#state.min>:not(.top){display:none}#state .top{cursor:pointer}#state b{color:#fff}#state .dim{color:#889}#state .now{margin:.3em 0;color:#9e9}#state .warn{color:#fc6}#state .bad{color:#f88}
#state button,.pisco-ui button{font:12px system-ui;margin:.2em .2em 0 0;padding:.25em .6em;background:#2d2d3a;color:#eef;border:1px solid #556;border-radius:4px;cursor:pointer}
#state button:hover,.pisco-ui button:hover{background:#3d3d55}#state button.main,.pisco-ui button.main{background:#2a4a35;border-color:#4a7}#state button.main:hover{background:#356045}
#state h4{margin:.7em 0 .2em;font-size:11px;font-weight:600;color:#99a;text-transform:uppercase;letter-spacing:.04em}
#state ul{list-style:none;margin:0;padding:0;max-height:11em;overflow:auto}#state li{cursor:pointer;padding:.05em .3em;border-radius:3px;white-space:nowrap}
#state li:hover{background:#2d2d3a;color:#fff}#state li.head .t{color:#8f8}#state li .tag{font-size:10px;padding:0 .35em;margin-left:.3em;border-radius:3px;background:#334}
#state .card{margin-top:.4em;padding:.4em .5em;border:1px solid #556;border-radius:4px;background:#24242e}#state .msg{color:#9ab;margin-top:.4em;white-space:pre-wrap}
body.dropping::after{content:'drop a .db file to continue from it';position:fixed;inset:0;display:flex;align-items:center;justify-content:center;font:20px system-ui;color:#fff;background:#203a2acc;border:3px dashed #6c8;z-index:10}`;
const short = (digest) => (digest || '?').replace(/^sha256:/, '').slice(0, 12);

// app: the app's name (its saves' folder); machine: whether it takes snapshots (an app that is not one: image may be null)
// request(): a snapshot of the running machine (false: it is not running); stop(): the machine stops (its workers end);
// restoreAt(id) (optional): go on from a snapshot in this page without loading it again; screen(text): what the
// console shows (a preview while scrubbing; null: the live screen again)
export async function openPageState({ q, image, app = null, machine = true, log, request, stop = () => {}, restoreAt = null, screen = () => {}, full = () => {} }) {
  const t0 = performance.now(), turso = q.get('turso') && syncUrl(q.get('turso')), given = q.get('state');
  const name = given && given !== '1' ? given : app || image?.settings.name || 'machine';
  const file = turso ? `pisco-${name}.${(await sha256(new TextEncoder().encode(turso))).slice(0, 6)}.db` : `pisco-${name}.db`;   // (a replica never takes a plain file's name: sync would replace it)
  const plainName = `pisco-${name}.db`;   // (the server's file: a plain one)
  const opfs = await navigator.storage.getDirectory();
  let msg = null, lastMsg = '';
  const say = (s, cls = '') => { log(`state: ${s}`); lastMsg = s; if (msg) { msg.textContent = s; msg.className = `msg ${cls}`; } };
  const tl = performance.now(), lib = await import(q.get('agentfs') || (turso ? '/npm/agentfs-sync-browser.js' : '/npm/agentfs-browser.js'));
  const tokenKey = `pisco-turso-token:${turso}`, local = /^http:/.test(turso || '');
  const token = turso && !local ? q.get('turso_token') || localStorage.getItem(tokenKey) || prompt(`Turso auth token for ${turso}`) || '' : '';
  if (turso && token) localStorage.setItem(tokenKey, token);
  // this browser, in the file's heads (machine:head:<device>)
  const device = localStorage.getItem('pisco-device') || `page-${[...crypto.getRandomValues(new Uint8Array(3))].map((x) => x.toString(16).padStart(2, '0')).join('')}`;
  localStorage.setItem('pisco-device', device);
  const host = `${navigator.userAgentData?.brands?.find((b) => /Chrom/.test(b.brand))?.brand || 'a browser'} on ${navigator.userAgentData?.platform || navigator.platform || 'a page'}${navigator.userAgentData?.mobile ? ' (mobile)' : ''}`;
  const connect = async () => { const c = await (turso ? lib.connect({ path: file, url: turso, authToken: token || undefined, clientName: 'pisco-page' }) : lib.connect(file)); await c.exec('PRAGMA cache_size=-65536').catch(() => {}); return c; };   // (a page cache of 64 MiB: through the wasm build, a snapshot written into a smaller one takes twice as long)
  const open = async (d) => lib.AgentFS.openWith(forAgentFS(d));
  const fileOf = async (f) => { try { return await (await opfs.getFileHandle(f)).getFile(); } catch { return null; } };
  const bytesOf = async (f = file) => new Uint8Array(await (await fileOf(f)).arrayBuffer());
  const sizeOf = async () => { let n = 0; for (const f of [file, `${file}-wal`]) n += (await fileOf(f))?.size || 0; return n; };
  const write = async (f, bytes) => {
    for (const x of [f, `${f}-wal`]) await opfs.removeEntry(x).catch(() => {});
    const w = await (await opfs.getFileHandle(f, { create: true })).createWritable(); await w.write(bytes); await w.close();
  };
  // a file from elsewhere in place of this browser's (a plain file): this browser's kept as <file>.previous (one, the last)
  const replace = async (bytes) => { if (await fileOf(file)) await write(`${file}.previous`, await bytesOf()).catch(() => {}); await write(file, bytes); };
  const once = (keys) => { const u = new URL(location.href); for (const k of keys) u.searchParams.delete(k); history.replaceState(null, '', u.href); };
  const times = { start: t0, lib: performance.now() - tl };   // the stages of going on, for the numbers on screen: fetched, opened, read, first output
  let incomingBytes = null;      // (a file fetched: put in place, or imported into the replica once it is open)
  const fetched = async (url, what) => {
    const t = performance.now(), r = await fetch(url, { cache: 'no-store' }); if (!r.ok) { say(`${what} has no state file (${r.status})`, 'warn'); return false; }
    const b = new Uint8Array(await r.arrayBuffer()); times.fetched = { ms: performance.now() - t, bytes: b.length };
    if (turso) incomingBytes = b; else await replace(b);
    say(`${what}: ${MB(b.length)} in ${(times.fetched.ms / 1000).toFixed(1)} s, in place of this browser's ${file}`); return true;
  };
  if (q.get('state_url')) await fetched(new URL(q.get('state_url'), location.href).href, q.get('state_url')).catch((e) => say(`${q.get('state_url')}: ${e.message}`, 'bad'));
  else if (q.get('pull') === '1') await fetched(`/state/${plainName}`, `the server's ${plainName}`).catch((e) => say(`pull: ${e.message}`, 'bad'));
  once(['state_url', 'pull', 'fresh', 'at', 'turso_token', 'tp']);   // (a reload goes on from the file's newest snapshot)
  let t = performance.now(), db = await connect(), afs = await open(db);
  if (turso) { const tp = performance.now(); await db.pull(); const st = await db.stats().catch(() => null); say(`pulled from ${turso}`);
    if (q.get('tp') === '1') times.fetched = { ms: performance.now() - tp, bytes: st?.networkReceivedBytes || 0 }; }   // (a teleport's: its numbers)
  if (incomingBytes) { await importBytes(afs, incomingBytes, say); await db.push(); incomingBytes = null; }
  times.opened = performance.now() - t;
  const checkpoint = () => (turso ? db.checkpoint() : db.exec('PRAGMA wal_checkpoint(TRUNCATE)'));
  let closing = Promise.resolve();   // (one at a time: the file is closed while it is read, and an app's save waits for it)
  const op = (fn) => (closing = closing.catch(() => {}).then(fn));
  // the file whole, as one SQLite file. A replica: its log written into it (checkpoint), read while it is closed. A
  // plain file: read as it is, with its log, while it stays open, and the two made one in a scratch copy (a checkpoint of
  // the open file can wait for ever, and so can closing it, after a large snapshot)
  const whole = () => op(async () => {
    if (turso) { await checkpoint(); await db.close(); try { return await bytesOf(); } finally { db = await connect(); afs = await open(db); } }
    const main = await bytesOf(), wal = await fileOf(`${file}-wal`);
    return wal?.size ? onScratch(main, () => {}, new Uint8Array(await wal.arrayBuffer())) : main;
  });
  const plain = async () => (turso ? plainBytes(await whole()) : whole());
  const cloudPush = async () => { const b = (await db.stats()).networkSentBytes; await db.push(); return (await db.stats()).networkSentBytes - b; };
  const reload = (params) => { const u = new URL(location.href); for (const k of ['fresh', 'at', 'pull', 'push', 'snapshot_on', 'state_url']) u.searchParams.delete(k); for (const [k, v] of Object.entries(params)) if (v === null) u.searchParams.delete(k); else u.searchParams.set(k, v); location.href = u.href; };

  // ---- moving the file: the server (a stand-in for a store of state files), a download, a file opened or dropped ----
  const push = async (to = plainName) => { const tp = performance.now(), b = await plain(); const r = await fetch(`/state/${to}`, { method: 'PUT', body: b });
    if (!r.ok) throw new Error(`push: ${r.status} ${await r.text()}`);
    say(`pushed ${MB(b.length)} to the server as ${to} in ${ms(tp)}${to === plainName ? `: SW_STATE=<states>/${plainName} goes on from it in Node` : ''}`); return { to, bytes: b.length }; };
  const download = async () => { const b = await plain(); el('a', { href: URL.createObjectURL(new Blob([b])), download: plainName }).click(); say(`${plainName}: ${MiB(b.length)}, a plain SQLite file`); };
  let incoming = null;
  const consider = async (f) => {
    const bytes = new Uint8Array(await f.arrayBuffer());
    let info = null;
    if (new TextDecoder().decode(bytes.subarray(0, 15)) !== 'SQLite format 3') info = { error: 'not a SQLite database' };
    else info = await onScratch(bytes, (a) => describe(a, app)).catch((e) => ({ error: e.message }));
    incoming = { name: f.name, size: bytes.length, bytes, info }; await draw();
  };
  const accept = async () => { const b = incoming.bytes; incoming = null;
    if (turso) { await importBytes(afs, b, say); say(`imported, pushed to ${turso}: ${MB(await cloudPush())}`); await draw(); return; }
    await db.close(); await replace(b); reload({}); };
  const openFile = () => { const i = el('input', { type: 'file', accept: '.db,application/vnd.sqlite3,application/x-sqlite3' }); i.onchange = () => i.files[0] && consider(i.files[0]).catch((e) => say(e.message, 'bad')); i.click(); };
  addEventListener('dragover', (e) => { if ([...e.dataTransfer.types].includes('Files')) { e.preventDefault(); document.body.classList.add('dropping'); } });
  addEventListener('dragleave', (e) => { if (!e.relatedTarget) document.body.classList.remove('dropping'); });
  addEventListener('drop', (e) => { e.preventDefault(); document.body.classList.remove('dropping'); const f = e.dataTransfer.files[0]; if (f) consider(f).catch((err) => say(err.message, 'bad')); });

  // ---- snapshots: on request, now and then (autosave), and when the page is hidden ----
  let current = null, started = null, waiting = [], saveChain = Promise.resolve();   // the snapshot this run went on from (then its own last); who waits for the next
  const snapshot = (note = '') => new Promise((resolve, reject) => { if (!request()) { reject(new Error('the machine is not running yet')); return; } waiting.push({ note, resolve, reject, t: performance.now() }); });
  const autosave = +(q.get('autosave') ?? 15), keepAuto = Math.max(1, +(q.get('autosave_keep') || 30));
  // what each snapshot of this run adds to (web/state.mjs saveSnapshot: seq -> id, 0 the one it went on from), and the
  // chunks of the snapshots taken and gone to lately (going back to one reads nothing from the file)
  const bases = new Map(), cache = new ChunkCache();
  let lastSave = performance.now(), saving = false;
  const auto = () => { if (saving || teleport?.away()) return; saving = true; snapshot('auto').catch(() => {}).finally(() => { saving = false; lastSave = performance.now(); }); };
  if (machine && autosave > 0) setInterval(() => { if (document.visibilityState === 'visible' && performance.now() - lastSave > autosave * 1000) auto(); }, 1000);
  addEventListener('visibilitychange', () => { if (machine && document.visibilityState === 'hidden' && autosave > 0 && performance.now() - lastSave > 2000) auto(); });

  // ---- the panel ----
  document.head.append(el('style', { textContent: css }));
  const panel = el('div', { id: 'state', className: q.get('panel') === 'min' ? 'min' : '' }); document.body.append(panel);
  const button = (label, fn, cls = '', title = '') => el('button', { textContent: label, className: cls, title, onclick: (e) => { e.currentTarget.blur(); return fn().catch((err) => say(err.message, 'bad')); } });
  let teleport = null, timeline = null;
  async function draw() {
    const { image: of, list, branches, last, saves } = await describe(afs, machine ? null : app), size = await sizeOf(), tips = new Map(branches.map((b) => [b.id, b]));
    const top = el('div', { className: 'top', title: 'click: fold or unfold', onclick: () => panel.classList.toggle('min') }, el('b', { textContent: file }), el('span', { className: 'dim', textContent: ` · ${turso ? `a replica of ${turso}` : 'in this browser (OPFS)'} · ${MiB(size)}` }));
    if (!machine) {   // an app's saves: what is in the file, and moving it
      panel.replaceChildren(top, el('div', { className: 'dim', textContent: `the saves of ${app} · ${saves.length} file${saves.length === 1 ? '' : 's'}${list.length ? ` · ${list.length} snapshot${list.length === 1 ? '' : 's'} of a machine` : ''} · this is ${device}` }));
      if (incoming) {
        const i = incoming.info, ok = i && !i.error;
        panel.append(el('div', { className: 'card' }, el('b', { textContent: incoming.name }), ` · ${MiB(incoming.size)}`, el('br'),
          ok ? `${i.saves.length} saved file${i.saves.length === 1 ? '' : 's'} of ${app}` : el('div', { className: 'bad', textContent: `not a state file: ${i?.error}` }),
          ok ? el('div', { className: 'warn', textContent: turso ? `continuing imports its saves into ${file}` : `continuing replaces this browser's ${file} (kept as ${file}.previous)` }) : null,
          ok ? button('Continue from it', accept, 'main') : null, button('Cancel', async () => { incoming = null; await draw(); })));
      }
      panel.append(el('h4', { textContent: 'Saves' }));
      if (!saves.length) panel.append(el('div', { className: 'dim', textContent: 'none yet' }));
      else { const ul = el('ul'); for (const f of saves) ul.append(el('li', { textContent: `${f.name} · ${f.size} bytes` })); panel.append(ul); }
    } else panel.replaceChildren(top,
      el('div', { className: 'dim', textContent: `${of?.name || image.settings.name || 'machine'} · image ${short(of?.digest || image.digest)} · ${list.length} snapshot${list.length === 1 ? '' : 's'}${branches.length > 1 ? `, ${branches.length} branches` : ''}${last ? `, the newest ${when(last.created)} by ${last.host}` : ''} · this is ${device}` }),
      el('div', { className: 'now', textContent: started ? `▶ this run ${started}` : '▶ starting…' }),
      el('div', {}, button('Take a snapshot', async () => { say('a snapshot…'); await snapshot(); }, 'main', 'the machine as it is now, kept in the file'),
        button('Teleport', async () => teleport.send(), 'main', 'a link and a QR code: opened anywhere, the machine goes on there from this moment'),
        list.length ? button('Continue from the newest', async () => reload({}), '', 'load the page again and go on from the newest snapshot') : null,
        button('Start over', async () => reload({ fresh: '1' }), '', 'boot the machine afresh: the file and its snapshots are kept')));
    if (machine && incoming) {
      const i = incoming.info, ok = i && !i.error && i.last && (!i.image || i.image.digest === image.digest);
      const why = !i || i.error ? `not a state file: ${i?.error}` : !i.last ? 'no snapshot in it' : !ok ? `the state of another image (${i.image?.name || '?'} ${short(i.image?.digest)}): open it with that image` : '';
      panel.append(el('div', { className: 'card' }, el('b', { textContent: incoming.name }), ` · ${MiB(incoming.size)}`, el('br'),
        i && !i.error ? `${i.image?.name || '?'} · image ${short(i.image?.digest)} · ${i.list.length} snapshot${i.list.length === 1 ? '' : 's'}${i.last ? `, the newest ${when(i.last.created)} by ${i.last.host}` : ''}` : '',
        why ? el('div', { className: 'bad', textContent: why }) : el('div', { className: 'warn', textContent: turso ? `continuing imports its snapshots into ${file}` : `continuing replaces this browser's ${file} (kept as ${file}.previous)` }),
        ok ? button('Continue from it', accept, 'main') : null, button('Cancel', async () => { incoming = null; await draw(); })));
    }
    if (machine) panel.append(el('h4', { textContent: 'Snapshots' }));
    if (!machine) {} else if (!list.length) panel.append(el('div', { className: 'dim', textContent: 'none yet: take one, or open or drop a .db file' }));
    else {
      const ul = el('ul');
      for (const [s, depth] of snapshotTree(list)) {
        const tip = tips.get(s.id), tags = [tip && (tip === branches[0] ? 'newest' : 'branch'), s.id === current && 'this run', !s.parent && 'booted', s.note === 'auto' && 'auto', ...(tip?.devices || []).filter((d) => d !== 'local').map((d) => (d === device ? 'this browser' : d))].filter(Boolean);
        ul.append(el('li', { className: tip === branches[0] ? 'head' : '', title: `${s.id}, pc ${s.pc}: click to go on from it`, onclick: () => goTo(s.id) },
          el('span', { textContent: `${' '.repeat(depth)}${s.parent ? '└ ' : '● '}` }), el('span', { className: 't', textContent: when(s.created) }),
          el('span', { className: 'dim', textContent: ` ${s.host} · ${MiB(s.chunks * (s.chunk || 65536))}` }), ...tags.map((x) => el('span', { className: 'tag', textContent: x }))));
      }
      panel.append(ul); requestAnimationFrame(() => { ul.scrollTop = ul.scrollHeight; });
    }
    panel.append(el('h4', { textContent: 'Move it' }), el('div', {},
      button('Push', () => push(), '', 'to the server (tools/serve.mjs --states): Node goes on from it there'), button('Pull', async () => reload({ pull: '1' }), '', "the server's file in place of this one"),
      button('Download', download), button('Open…', async () => openFile(), '', 'or drop a .db file on the page'),
      ...(turso ? [button('Push to Turso', async () => say(`pushed to ${turso}: ${MB(await cloudPush())}`)), button('Pull from Turso', async () => { const n = (await listBranches(afs)).length; await db.pull(); await draw(); say(`pulled from ${turso}: ${(await listBranches(afs)).length} branches (${n} before)`); })] : [])));
    const card = teleport?.card(); if (card) panel.append(card);
    msg = el('div', { className: 'msg', textContent: lastMsg }); panel.append(msg);
    timeline?.update(list, branches, current);
  }
  // go on from a snapshot: in this page when the host can (restoreAt), else by loading it again
  const goTo = async (id) => { if (restoreAt && await restoreAt(id)) { current = id; started = `went back to ${id}`; await draw(); return; } reload({ at: id }); };
  // a new tab that goes on from a snapshot on its own branch: a copy of this file under another name (two tabs cannot
  // hold one file in OPFS), the new tab another device in its heads
  const forkTab = async (id) => {
    const copy = `${name}-fork-${[...crypto.getRandomValues(new Uint8Array(2))].map((x) => x.toString(16).padStart(2, '0')).join('')}`;
    await write(`pisco-${copy}.db`, await plain());
    const u = new URL(location.href); u.searchParams.set('state', copy); u.searchParams.set('at', id); u.searchParams.delete('room'); u.searchParams.delete('turso');
    open_(u.href); say(`forked ${id} into a new tab (pisco-${copy}.db)`);
  };
  const open_ = (href) => window.open(href, '_blank');
  const api = { leaseOf, claimLease, fork, heads, q, file, plainName, device, host, turso, say, draw, snapshot, push, plain, whole, cloudPush, reload, stop, times, afs: () => afs, db: () => db, current: () => current, screen };
  if (machine) {
    teleport = startTeleport(api);
    timeline = startTimeline({ ...api, goTo, forkTab, manifest: (id) => readJSON(afs, `/machine/snapshots/${id}.json`) });
  }
  if (machine) draw().catch((e) => say(e.message, 'bad'));   // (not waited for: going on does not wait for the panel)
  else await draw();
  const pushed = async () => { if (turso) { const b = await cloudPush(); say(`pushed to ${turso}: ${MB(b)}`); } };

  return {
    file, pushFile: () => push(),
    // the app's saves (rt/vfs.c's store): read before it starts, written as it saves (web/browser/main.js persist).
    // With &turso, each save is pushed once it is in the file
    saves: () => op(() => readSaves(afs, app)),
    keep: (name, data) => op(async () => { await writeSave(afs, app, name, data, host); await pushed(); await draw().catch(() => {}); }),
    drop: (name) => op(async () => { await removeSave(afs, app, name, host); await pushed(); await draw().catch(() => {}); }),
    // the snapshot to go on from, or null: boot
    async restore() {
      const fresh = async (why) => { started = why; await draw(); return null; };
      if (q.get('fresh') === '1') return fresh('started over (the file keeps its snapshots)');
      const tr = performance.now(), at = q.get('at') || await whereNow(afs), tw = performance.now();
      const got = await loadSnapshot(afs, at, { log: (s) => say(s), cache }); if (!got) return fresh('booted (the file had no snapshot)');
      times.read = performance.now() - tr; const tl = performance.now();
      const want = await readJSON(afs, '/machine/image.json');
      if (want && want.digest !== image.digest) { say(`${file} is the state of image ${want.digest}, not this one`, 'bad'); return fresh('booted: the file is of another image'); }
      // going on takes the machine's lease (web/state.mjs): it hops here, and the device that had it is told it moved
      if (q.get('fork') !== '1') await claimLease(afs, device, { head: got.manifest.id });   // (&fork=1: on a branch of its own, the lease left where it is)
      await noteRestore(afs, got.manifest.id, host, { device });
      if (turso) await db.push();
      current = got.manifest.id;
      started = `went on from the snapshot of ${when(got.manifest.created)} by ${got.manifest.host}`; draw().catch(() => {});   // (not waited for: the machine goes on first)
      teleport.arrived(got.manifest); times.restored = performance.now();
      console.log(`state: going on: where ${(tw - tr).toFixed(0)} ms, read ${(tl - tw).toFixed(0)} ms, the lease and the log ${(times.restored - tl).toFixed(0)} ms`);
      bases.clear(); bases.set(0, current);
      return { pc: got.manifest.pc, pages: got.manifest.pages, chunk: got.manifest.chunk, chunks: got.chunks, screen: got.manifest.screen, side: got.manifest.side, id: got.manifest.id, from: got.manifest.host };
    },
    // a snapshot to go on from in this page, without a reload (main.js restoreAt): its chunks from the cache, the
    // rest from the file
    async load(id) {
      const got = await loadSnapshot(afs, id, { log: (s) => say(s), cache }); if (!got) throw new Error(`no snapshot ${id}`);
      if (q.get('fork') !== '1') await claimLease(afs, device, { head: id });
      await noteRestore(afs, id, host, { device });
      current = id; bases.clear(); bases.set(0, id);
      return { pc: got.manifest.pc, pages: got.manifest.pages, chunk: got.manifest.chunk, chunks: got.chunks, screen: got.manifest.screen, side: got.manifest.side, id, from: got.manifest.host };
    },
    list: () => listSnapshots(afs),
    // the console's first output after going on: the end of the stages (times), on screen
    output() { if (times.output === undefined && current) { times.output = performance.now(); teleport.firstOutput(times); } },   // (ms since the page was opened)
    // the worker's snapshot (host_snapshot): kept in the file, its parent the snapshot this run went on from (or its last)
    save(s) { const w = waiting.shift(); return (saveChain = saveChain.catch(() => {}).then(() => keep(s, w))); },
  };
  // one snapshot written at a time (each is one transaction)
  async function keep(s, w) {
      const ts = performance.now();
      try {
        if (turso) await db.pull();   // (has the machine moved to another device since?)
        const auto = w?.note === 'auto';
        const id = await saveSnapshot(afs, { ...s, auto, parent: current, note: w?.note || '', host, image: { digest: image.digest, name: image.settings.name } }, { log: say, device, bases, cache });
        current = id; const saved = performance.now() - ts;
        if (auto) await pruneSnapshots(afs, { keep: keepAuto, log: say });
        if (!w?.note) say(`snapshot ${id} kept in ${file}`);
        if (q.get('push') === '1') await push();
        let pushed = null; if (turso) { const tp = performance.now(); pushed = { bytes: await cloudPush(), ms: performance.now() - tp }; if (!w?.note) say(`snapshot ${id} pushed to ${turso}: ${MB(pushed.bytes)}`); }
        await draw(); teleport.saved();
        w?.resolve({ id, captured: w ? ts - w.t : 0, saved, pushed });
        return id;
      } catch (e) {
        if (e.code === 'MOVED') { await draw(); teleport.movedAway(e.lease); w?.reject(e); return null; }   // (not kept: the machine runs elsewhere)
        if (e.base) full();   // (the snapshot it adds to is not in the file: the next one looks at all the memory)
        w?.reject(e); throw e; }
  }
}
