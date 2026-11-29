// SPDX-License-Identifier: GPL-2.0-or-later
// An app's state in the page (web/state.mjs): an AgentFS database in OPFS, through agentfs-sdk on Turso's wasm build
// (bundled into /npm/agentfs-browser.js by tools/setup-agentfs.sh). A machine's snapshots are in it, and an app's saves
// (what rt/vfs.c's store keeps: S:\, a desktop app's own folder) in /saves/<the app's name>/. The panel it adds: take a
// snapshot (a machine), push the file to the server or pull one from it (tools/serve.mjs --states: Node's runs read and
// write the same files), download it, open one, go back to any snapshot in it, or boot afresh.
// Options: &state=<name> (the file: pisco-<name>.db; &state=1 or, for a machine, none: the app's name; &state=0: none;
//          an app that is not a machine keeps its saves in OPFS's folder unless &state is given), &fresh=1, &at=<snapshot id>,
//          &pull=1 (the server's file first), &snapshot_on=<text> (a snapshot when the console prints it, then &push=1;
//          &push=1 for an app that is not a machine: the file pushed when it ends),
//          &turso=<a database's URL on a Turso sync server> (the file, pisco-<name>.<the URL's hash>.db, is its replica, on
//          Turso's sync build: pulled when the page opens, pushed after each snapshot, ☁ pull and ☁ push; for Turso's cloud
//          its token is asked once and kept in this browser's localStorage, a server of this machine (http://) needs none)
// The panel lists the snapshots as a tree's branches (web/state.mjs, listBranches): the snapshots no other goes on from,
// each with the devices whose head it is. The page goes on from the newest unless &at= says another.
import { saveSnapshot, loadSnapshot, listSnapshots, listBranches, noteRestore, readJSON, readSaves, writeSave, removeSave, forAgentFS, sha256, importState, stripSync, leaseOf, claimLease, fork, whereNow, syncUrl } from '../state.mjs';

// A replica stays portable (docs/research/state-sync.md): what leaves the page is a plain file, sync's tables dropped,
// and a plain file that comes in is imported into the replica, never put in its place (sync would replace it with the
// server's). Both on a scratch file in OPFS, opened with Turso's plain wasm build
async function onScratch(bytes, fn) {
  const opfs = await navigator.storage.getDirectory(), name = `pisco-scratch-${Date.now()}.db`;
  const w = await (await opfs.getFileHandle(name, { create: true })).createWritable(); await w.write(bytes); await w.close();
  const lib = await import('/npm/agentfs-browser.js'), db = await lib.connect(name);
  try { await fn(await lib.AgentFS.openWith(db), db); await db.exec('PRAGMA wal_checkpoint(TRUNCATE)'); await db.close(); return new Uint8Array(await (await (await opfs.getFileHandle(name)).getFile()).arrayBuffer()); }
  finally { for (const f of [name, `${name}-wal`]) await opfs.removeEntry(f).catch(() => {}); }
}
// a replica's file whole -> a plain .db
export const plainBytes = (bytes) => onScratch(bytes, (afs, db) => stripSync(db));
// a plain .db's snapshots, heads and log, into a state (a replica: push after)
export const importBytes = (afs, bytes, log) => onScratch(bytes, (from) => importState(afs, from, { log }));

const css = `#state{position:fixed;top:.5em;right:.5em;max-width:30em;background:#1c1c24ee;border:1px solid #445;border-radius:6px;padding:.5em .7em;font:12px/1.4 system-ui,sans-serif;color:#ccd;z-index:9}
#state b{color:#fff}#state button{font:12px system-ui;margin:.15em .15em 0 0;padding:.2em .6em;background:#2d2d3a;color:#eef;border:1px solid #556;border-radius:4px;cursor:pointer}
#state button:hover{background:#3d3d55}#state ol{margin:.4em 0 0;padding-left:1.4em;max-height:12em;overflow:auto}#state li{cursor:pointer}#state li:hover{color:#fff}
#state li.head{color:#8f8}#state .msg{color:#9ab;margin-top:.3em;white-space:pre-wrap}`;

// app: the app's name (its saves' folder); machine: whether it takes snapshots
export async function openPageState({ q, image, app, machine = true, log, request }) {
  const turso = q.get('turso') && syncUrl(q.get('turso')), given = q.get('state'), name = given && given !== '1' ? given : app || image?.settings.name || 'machine';
  const file = turso ? `pisco-${name}.${(await sha256(new TextEncoder().encode(turso))).slice(0, 6)}.db` : `pisco-${name}.db`;   // (a replica never takes a plain file's name: sync would replace it)
  const opfs = await navigator.storage.getDirectory();
  const say = (s) => { log(`state: ${s}`); if (msg) msg.textContent = s; };
  let msg = null;
  const lib = await import(q.get('agentfs') || (turso ? '/npm/agentfs-sync-browser.js' : '/npm/agentfs-browser.js'));
  const tokenKey = `pisco-turso-token:${turso}`, local = /^http:/.test(turso || '');
  const token = turso && !local ? localStorage.getItem(tokenKey) || prompt(`Turso auth token for ${turso}`) || '' : '';
  if (turso && token) localStorage.setItem(tokenKey, token);
  // this browser, in the file's heads (machine:head:<device>)
  const device = localStorage.getItem('pisco-device') || `page-${[...crypto.getRandomValues(new Uint8Array(3))].map((x) => x.toString(16).padStart(2, '0')).join('')}`;
  localStorage.setItem('pisco-device', device);
  const connect = () => (turso ? lib.connect({ path: file, url: turso, authToken: token || undefined, clientName: 'pisco-page' }) : lib.connect(file));
  const open = async (d) => lib.AgentFS.openWith(forAgentFS(d));
  const bytesOf = async () => new Uint8Array(await (await (await opfs.getFileHandle(file)).getFile()).arrayBuffer());
  const replace = async (bytes) => {
    for (const f of [file, `${file}-wal`]) await opfs.removeEntry(f).catch(() => {});
    const w = await (await opfs.getFileHandle(file, { create: true })).createWritable(); await w.write(bytes); await w.close();
  };
  if (q.get('pull') === '1' && !turso) {
    const r = await fetch(`/state/${file}`);
    if (r.ok) { await replace(new Uint8Array(await r.arrayBuffer())); say(`pulled ${file} from the server`); } else say(`the server has no ${file} (${r.status})`);
  }
  let db = await connect(), afs = await open(db);
  if (turso) { await db.pull(); say(`pulled from ${turso}`); }
  const plainName = `pisco-${name}.db`;   // (the dev server's file, ⇪ and ⇩: a plain one)
  if (turso && q.get('pull') === '1') {
    const r = await fetch(`/state/${plainName}`);
    if (r.ok) { await importBytes(afs, new Uint8Array(await r.arrayBuffer()), say); await db.push(); } else say(`the server has no ${plainName} (${r.status})`);
  }
  // one thing at a time on the file: a save, or reading it whole (which closes and opens it again)
  let ops = Promise.resolve(); const op = (fn) => { const p = ops.then(fn); ops = p.catch(() => {}); return p; };
  // the file whole, as one SQLite file: its log written into it, then read while the database is closed
  const checkpoint = () => (turso ? db.checkpoint() : db.exec('PRAGMA wal_checkpoint(TRUNCATE)'));
  const whole = () => op(async () => { await checkpoint(); await db.close(); try { return await bytesOf(); } finally { db = await connect(); afs = await open(db); } });
  const cloudPush = async () => { const b = (await db.stats()).networkSentBytes; await db.push(); return ((await db.stats()).networkSentBytes - b) / 1048576; };
  const host = `${navigator.userAgentData?.brands?.find((b) => /Chrom/.test(b.brand))?.brand || 'a browser'} on ${navigator.platform || 'a page'}`;

  // the panel
  const style = document.createElement('style'); style.textContent = css; document.head.append(style);
  const panel = document.createElement('div'); panel.id = 'state'; document.body.append(panel);
  const reload = (params) => { const u = new URL(location.href); for (const k of ['fresh', 'at', 'pull', 'push', 'snapshot_on']) u.searchParams.delete(k); for (const [k, v] of Object.entries(params)) u.searchParams.set(k, v); location.href = u.href; };
  const plain = async () => (turso ? plainBytes(await whole()) : whole());
  const push = async () => { const b = await plain(); const r = await fetch(`/state/${plainName}`, { method: 'PUT', body: b }); say(r.ok ? `pushed ${plainName} (${(b.length / 1048576).toFixed(1)} MiB) to the server: SW_STATE=<states>/${plainName} goes on from it in Node` : `push: ${r.status} ${await r.text()}`); };
  const download = async () => { const b = await plain(); const a = document.createElement('a'); a.href = URL.createObjectURL(new Blob([b])); a.download = plainName; a.click(); say(`${plainName}: ${(b.length / 1048576).toFixed(1)} MiB, a plain SQLite file`); };
  const openFile = () => { const i = document.createElement('input'); i.type = 'file'; i.accept = '.db'; i.onchange = async () => {
    const bytes = new Uint8Array(await i.files[0].arrayBuffer());
    if (turso) { await importBytes(afs, bytes, say); say(`${i.files[0].name} imported, pushed to ${turso}: ${(await cloudPush()).toFixed(2)} MiB`); await draw(); return; }
    await db.close(); await replace(bytes); reload({}); }; i.click(); };
  let current = null, pending = null;   // (pending: a snapshot refused because the machine moved, kept for a fork)
  const keep = async (s) => {
    if (turso) await db.pull();   // (has the machine moved to another device since?)
    let id;
    try { id = await op(() => saveSnapshot(afs, { ...s, parent: current, host, image: { digest: image.digest, name: image.settings.name } }, { log: say, device })); }
    catch (e) { if (e.code !== 'MOVED') throw e; pending = s; await draw(); say(`the machine has moved to ${e.lease.device}: this snapshot is not kept. Take it back, or fork`); return null; }
    pending = null; current = id; await draw(); say(`snapshot ${id} kept in ${file}`);
    if (q.get('push') === '1') await push();
    if (turso) { say(`snapshot ${id} pushed to ${turso}: ${(await cloudPush()).toFixed(2)} MiB`); db.pull().catch(() => {}); }   // (its echo: web/run-node.mjs)
    return id;
  };
  async function draw() {
    const list = await listSnapshots(afs), branches = await listBranches(afs), head = await afs.kv.get(`machine:head:${device}`);
    const tips = new Map(branches.map((b) => [b.id, b])), saved = app ? (await readSaves(afs, app, { data: false })).length : 0;
    const counts = [machine || list.length ? `${list.length} snapshot${list.length === 1 ? '' : 's'}${branches.length > 1 ? `, ${branches.length} branches` : ''}` : '', app && !machine ? `${saved} saved file${saved === 1 ? '' : 's'} of ${app}` : ''].filter(Boolean).join(' · ');
    panel.innerHTML = `<b>${file}</b> · AgentFS in OPFS${turso ? ` · a replica of ${turso}` : ''} · ${counts} · this is ${device}<br>`;
    const button = (label, fn) => { const b = document.createElement('button'); b.textContent = label; b.onclick = () => fn().catch((e) => say(e.message)); panel.append(b); };
    // the lease (web/state.mjs): where the machine runs
    const lease = machine ? await leaseOf(afs, device) : null;
    if (lease?.held && !lease.mine) {
      const b = document.createElement('div'); b.innerHTML = `<b>moved to ${lease.device}</b> (${lease.head || 'no snapshot'}) `; panel.append(b);
      button('⤺ take it back', async () => { const l = await claimLease(afs, device); if (turso) await db.push(); reload({ at: l.head }); });
      button('⑂ fork', async () => { await fork(afs, device); if (pending) await keep(pending); else { await draw(); say('forked: this device\'s snapshots are a branch of its own'); } });
      panel.append(document.createElement('br'));
    } else if (lease?.mine) panel.append(Object.assign(document.createElement('div'), { textContent: `▶ the machine runs here (its lease until ${lease.until.slice(11, 19)})` }));
    if (machine) button('📸 snapshot', async () => { if (!request()) say('the machine is not running'); else say('a snapshot…'); });
    button('⇪ push', push); button('⇩ pull', async () => reload({ pull: '1' })); button('⬇ .db', download); button('📂 open', async () => openFile());
    if (machine) button('↺ boot afresh', async () => reload({ fresh: '1' }));
    if (turso) { button('☁ push', async () => say(`pushed to ${turso}: ${(await cloudPush()).toFixed(2)} MiB`)); button('☁ pull', async () => { const n = (await listBranches(afs)).length; await db.pull(); await draw(); say(`pulled from ${turso}: ${(await listBranches(afs)).length} branches (${n} before)`); }); }
    const ol = document.createElement('ol');
    for (const s of machine ? list.slice().reverse() : []) {   // (an app that is not a machine: the file's snapshots are another's, counted above)
      const li = document.createElement('li'); if (s.id === head) li.className = 'head';
      const tip = tips.get(s.id);
      li.textContent = `${s.created.slice(11, 19)} ${s.id === current ? '▶ ' : ''}${tip ? '⑂ ' : ''}from ${s.device || s.host}${s.parent ? '' : ' (first)'} · ${s.chunks} chunks${tip?.devices.length ? ` · head of ${tip.devices.join(', ')}` : ''}`;
      li.title = `${s.id}, pc ${s.pc}: click to go on from it`; li.onclick = () => reload({ at: s.id }); ol.append(li);
    }
    panel.append(ol);
    msg = document.createElement('div'); msg.className = 'msg'; panel.append(msg);
  }
  await draw();
  const pushed = async () => { if (turso) { await db.push(); say(`pushed to ${turso}`); } };

  return {
    file, pushFile: push,
    // the app's saves (rt/vfs.c's store): read before it starts, written as it saves (web/browser/main.js persist).
    // With &turso, each save is pushed once it is in the file
    saves: () => op(() => readSaves(afs, app)),
    keep: (name, data) => op(async () => { await writeSave(afs, app, name, data, host); await pushed(); await draw().catch(() => {}); }),
    drop: (name) => op(async () => { await removeSave(afs, app, name, host); await pushed(); await draw().catch(() => {}); }),
    // the snapshot to go on from, or null: boot
    async restore() {
      if (q.get('fresh') === '1') return null;
      const got = await loadSnapshot(afs, q.get('at') || await whereNow(afs), { log: (s) => say(s) }); if (!got) return null;
      const want = await readJSON(afs, '/machine/image.json');
      if (want && want.digest !== image.digest) { say(`${file} is the state of image ${want.digest}, not this one: booting`); return null; }
      // going on takes the machine's lease: it hops here, and the device that had it is told it moved
      await claimLease(afs, device, { head: got.manifest.id }); await noteRestore(afs, got.manifest.id, host, { device });
      if (turso) await db.push();
      current = got.manifest.id; await draw();
      return { pc: got.manifest.pc, pages: got.manifest.pages, chunks: got.chunks, screen: got.manifest.screen, side: got.manifest.side, id: got.manifest.id, from: got.manifest.host };
    },
    // the worker's snapshot (host_snapshot): kept in the file
    save: keep,
    // for another panel (the UX's): the state as it is now, and the database's sync, both through web/state.mjs's API
    // (leaseOf, claimLease, fork, heads, listBranches): state.afs(), state.device, state.pull(), state.push()
    afs: () => afs, device, turso,
    pull: async () => { if (turso) await db.pull(); await draw(); },
    push: async () => (turso ? cloudPush() : 0),
    redraw: () => draw(),
  };
}
