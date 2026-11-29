// SPDX-License-Identifier: GPL-2.0-or-later
// tools/state.mjs: a machine's state file (web/state.mjs) by hand, as one plain SQLite file or a replica of one on a
// Turso sync server (docs/research/state-sync.md).
//   node tools/state.mjs [tree] <file> [--json]       its image, size and snapshots as a tree by their parents, the
//                                                    head marked (pisco state <file>)
//   node tools/state.mjs branches <file>             its branches, the newest first (SW_SNAPSHOT_AT=<id> goes on from one)
//   node tools/state.mjs export <file> <out.db>      the file as one plain .db: no account, no network, no sync metadata
//                                                    (with SW_STATE_URL, <file> is a replica, pulled first: the server's)
//   node tools/state.mjs import <from.db> <file>     <from.db>'s snapshots, heads and log kept in <file> too (with
//                                                    SW_STATE_URL, <file> is a replica, and they are pushed)
// SW_STATE_TOKEN is the server's token, as for web/run-node.mjs.
import fs from 'node:fs'; import path from 'node:path';
import { listBranches, listSnapshots, readJSON, snapshotTree, importState, stripSync, forAgentFS, syncUrl, useBuffer } from '../web/state.mjs';
const npm = process.env.PISCO_NPM || new URL('../out/npm/node_modules/', import.meta.url).href;
const { AgentFS } = await import(npm + 'agentfs-sdk/dist/index_node.js');
useBuffer((u8) => Buffer.from(u8.buffer, u8.byteOffset, u8.length));
const argv = process.argv.slice(2).filter((x) => x !== '--json'), json = argv.length < process.argv.length - 2;
if (argv.length === 1) argv.unshift('tree');   // (a file alone: its tree)
const [cmd, a, b] = argv, url = process.env.SW_STATE_URL;
const usage = () => { console.error('usage: node tools/state.mjs [tree] <file> [--json] | branches <file> | export <file> <out.db> | import <from.db> <file>'); process.exit(2); };
const isReplica = (f) => fs.existsSync(`${f}-info`);
// a state file: a replica (pulled) when there is a URL, else plain. Returns { afs, sync }
async function open(file) {
  file = path.resolve(file);
  if (!url) return { afs: await AgentFS.open({ path: file }), sync: null };
  if (fs.existsSync(file) && !isReplica(file)) { console.error(`${file} is not a replica: import it into one (node tools/state.mjs import ${file} <replica>)`); process.exit(2); }
  const { connect } = await import(npm + '@tursodatabase/sync/dist/promise.js');
  const sync = await connect({ path: file, url: syncUrl(url), authToken: process.env.SW_STATE_TOKEN, clientName: 'pisco-tool' });
  await sync.pull();
  return { afs: await AgentFS.openWith(forAgentFS(sync)), sync };
}
const close = async ({ afs, sync }) => { if (sync) { await sync.checkpoint(); await sync.close(); } else { await afs.getDatabase().prepare('PRAGMA wal_checkpoint(TRUNCATE)').all(); await afs.close(); } };

if (cmd === 'tree' && a) {
  if (!fs.existsSync(a)) { console.error(`${a}: no such file`); process.exit(1); }
  const size = ['', '-wal'].reduce((n, x) => n + (fs.existsSync(a + x) ? fs.statSync(a + x).size : 0), 0);
  const s = await open(a), afs = s.afs;
  const image = await readJSON(afs, '/machine/image.json'), list = await listSnapshots(afs), branches = await listBranches(afs);
  const head = branches[0]?.id || null, tips = new Map(branches.map((x) => [x.id, x]));
  await close(s);
  if (json) { console.log(JSON.stringify({ file: a, size, image, head, branches, snapshots: list }, null, 1)); process.exit(0); }
  const MiB = (n) => `${(n / 1048576).toFixed(1)} MiB`;
  console.log(`${a}: ${MiB(size)}, ${image ? `the state of ${image.name || 'an image'} (${image.digest})` : 'no image yet'}, ${list.length} snapshot${list.length === 1 ? '' : 's'}, ${branches.length} branch${branches.length === 1 ? '' : 'es'}`);
  for (const [x, depth] of snapshotTree(list)) {
    const tip = tips.get(x.id);
    console.log(`${x.id === head ? '*' : ' '} ${'  '.repeat(depth)}${x.parent ? '└ ' : '● '}${x.id}  ${x.created.replace('T', ' ').replace(/\..*/, '')} UTC  ${x.device && x.device !== 'local' ? `${x.device}, ` : ''}${x.host}  ${MiB(x.chunks * (x.chunk || 65536))} of memory${tip?.devices.length ? `  (head of ${tip.devices.join(', ')})` : ''}`);
  }
  if (head) console.log(`* the newest branch: pisco run <image> --state ${a} goes on from it (--at <id>: another; --fresh: boot)`);
} else if (cmd === 'branches' && a) {
  const s = await open(a);
  for (const x of await listBranches(s.afs)) console.log(`${x.id}  ${x.created.slice(0, 19)}Z by ${x.device || x.host}${x.devices.length ? ` (head of ${x.devices.join(', ')})` : ''}${x.fork ? `, parts at ${x.fork}` : ''}`);
  await close(s);
} else if (cmd === 'export' && a && b) {
  const s = await open(a); await close(s);   // (its log written into the file)
  const src = path.resolve(a), out = path.resolve(b);
  if (fs.existsSync(`${src}-wal`) && fs.statSync(`${src}-wal`).size) { console.error(`${src}-wal is not empty: the file is open elsewhere`); process.exit(1); }
  for (const x of ['', '-wal', '-shm']) fs.rmSync(out + x, { force: true });
  fs.copyFileSync(src, out);
  const plain = await AgentFS.open({ path: out });
  await stripSync(plain.getDatabase());
  const n = (await listBranches(plain)).length;
  await plain.getDatabase().prepare('PRAGMA wal_checkpoint(TRUNCATE)').all(); await plain.close();
  for (const x of ['-wal', '-shm']) if (fs.existsSync(out + x) && !fs.statSync(out + x).size) fs.rmSync(out + x);
  console.log(`${out}: ${(fs.statSync(out).size / 1048576).toFixed(1)} MiB, ${n} branch${n === 1 ? '' : 'es'}, a plain SQLite file`);
} else if (cmd === 'import' && a && b) {
  const from = await AgentFS.open({ path: path.resolve(a) }), s = await open(b);
  await importState(s.afs, from, { log: console.log });
  if (s.sync) { await s.sync.push(); console.log(`pushed to ${url}`); }
  await from.close(); await close(s);
} else usage();
