// SPDX-License-Identifier: GPL-2.0-or-later
// tools/state.mjs: a machine's state file (web/state.mjs) by hand, as one plain SQLite file or a replica of one on a
// Turso sync server (docs/research/state-sync.md).
//   node tools/state.mjs branches <file>             its branches, the newest first (SW_SNAPSHOT_AT=<id> goes on from one)
//   node tools/state.mjs export <file> <out.db>      the file as one plain .db: no account, no network, no sync metadata
//                                                    (with SW_STATE_URL, <file> is a replica, pulled first: the server's)
//   node tools/state.mjs import <from.db> <file>     <from.db>'s snapshots, heads and log kept in <file> too (with
//                                                    SW_STATE_URL, <file> is a replica, and they are pushed)
// SW_STATE_TOKEN is the server's token, as for web/run-node.mjs.
import fs from 'node:fs'; import path from 'node:path';
import { listBranches, importState, stripSync, forAgentFS, syncUrl, useBuffer } from '../web/state.mjs';
const npm = process.env.PISCO_NPM || new URL('../out/npm/node_modules/', import.meta.url).href;
const { AgentFS } = await import(npm + 'agentfs-sdk/dist/index_node.js');
useBuffer((u8) => Buffer.from(u8.buffer, u8.byteOffset, u8.length));
const [cmd, a, b] = process.argv.slice(2), url = process.env.SW_STATE_URL;
const usage = () => { console.error('usage: node tools/state.mjs branches <file> | export <file> <out.db> | import <from.db> <file>'); process.exit(2); };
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

if (cmd === 'branches' && a) {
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
