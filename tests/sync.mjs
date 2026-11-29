// SPDX-License-Identifier: GPL-2.0-or-later
// tests/sync.mjs <dir> <url>: a machine's state file on two devices (web/state.mjs), each a replica of one database on
// a Turso sync server (tests/sync.sh starts one). Synthetic memory: 64 chunks of 64 KiB that gzip as a machine's do.
// Device A snapshots and pushes; B pulls it; A snapshots again with 3 chunks changed, and the push must carry those
// 3 chunks, not the 64. Then A and B both go on from that snapshot, each changes other chunks, snapshots, pushes and
// pulls (B, which does not hold the lease, is refused, then forks): both branches must be in both files, every chunk
// of every snapshot as it was written, and the log whole. Then B takes the lease back, at A's newest snapshot.
// Then an app's saves (S1) on both devices: a file saved on both, files saved on one. Then an S0 file (written with
// AgentFS's own inode numbers) is imported into a replica. Prints what it measured.
import fs from 'node:fs';
const [dir, url] = process.argv.slice(2);
const npm = process.env.PISCO_NPM || new URL('../out/npm/node_modules/', import.meta.url).href;
const { connect } = await import(npm + '@tursodatabase/sync/dist/promise.js');
const { AgentFS } = await import(npm + 'agentfs-sdk/dist/index_node.js');
const st = await import('../web/state.mjs');
st.useBuffer((u8) => Buffer.from(u8.buffer, u8.byteOffset, u8.length));
const fail = (s) => { console.log(`FAIL ${s}`); process.exit(1); };
fs.rmSync(dir, { recursive: true, force: true }); fs.mkdirSync(dir, { recursive: true });

const open = async (device) => {
  const db = await connect({ path: `${dir}/${device}.db`, url, clientName: device });
  return { db, device, afs: await AgentFS.openWith(st.forAgentFS(db)) };
};
// a chunk: a quarter of it random nibbles, the rest zeros (it gzips to about a seventh, as a kernel's memory does),
// different for each (i, salt)
const chunk = (i, salt) => { const d = new Uint8Array(65536); let x = (i + 1) * 2654435761 ^ (salt + 1) * 40503; for (let k = 0; k < 16384; k++) { x ^= x << 13; x ^= x >>> 17; x ^= x << 5; d[k] = x & 15; } return d; };
const memory = (salt = 0) => Array.from({ length: 64 }, (_, i) => ({ index: i, data: chunk(i, salt) }));
const changed = (mem, which, salt) => mem.map((c) => (which(c.index) ? { index: c.index, data: chunk(c.index, salt) } : c));
const snap = (X, chunks, parent) => st.saveSnapshot(X.afs, { pc: 0x1000, pages: 4096, chunks, parent, screen: `${X.device}\n`, host: `test ${X.device}`, image: { digest: 'sha256:test', name: 'test' } }, { device: X.device });
const wire = async (X, fn) => { const a = await X.db.stats(); await fn(); const b = await X.db.stats(); return { sent: b.networkSentBytes - a.networkSentBytes, got: b.networkReceivedBytes - a.networkReceivedBytes }; };
const kb = (n) => `${(n / 1024).toFixed(0)} KiB`;
const gz = async (mem) => (await Promise.all(mem.map(async (c) => (await new Response(new Blob([c.data]).stream().pipeThrough(new CompressionStream('gzip'))).arrayBuffer()).byteLength))).reduce((a, b) => a + b, 0);

// ---- one device after the other; what a push carries ----
const A = await open('a');
const m0 = memory(), s1 = await snap(A, m0, null), p1 = await wire(A, () => A.db.push());
const B = await open('b'), b1 = { got: (await B.db.stats()).networkReceivedBytes };   // (its first pull is in connect)
if ((await st.listBranches(B.afs))[0]?.id !== s1) fail(`B does not see A's snapshot ${s1}`);
const m1 = changed(m0, (i) => i < 3, 1), s2 = await snap(A, m1, s1), p2 = await wire(A, () => A.db.push()), b2 = await wire(B, () => B.db.pull());
const z0 = await gz(m0), z3 = await gz(m1.slice(0, 3));
console.log(`push 1 (64 chunks, ${kb(z0)} gzipped): ${kb(p1.sent)} sent; B's first pull ${kb(b1.got)}`);
console.log(`push 2 (3 chunks changed, ${kb(z3)} gzipped): ${kb(p2.sent)} sent; B's pull ${kb(b2.got)}`);
if (p2.sent > p1.sent / 5) fail(`the second push sent ${p2.sent} bytes: more than the changed chunks`);
const got = await st.loadSnapshot(B.afs);
if (got.manifest.id !== s2) fail(`B goes on from ${got.manifest.id}, not ${s2}`);

// ---- both go on from s2: two branches ----
const ma = changed(m1, (i) => i >= 10 && i < 14, 2), mb = changed(m1, (i) => i >= 50, 3);
// (B holds the state, A the lease: B is told the machine moved, and forks)
const sa = await snap(A, ma, s2);
const moved = await snap(B, mb, s2).then(() => null, (e) => e);
if (moved?.code !== 'MOVED' || moved.lease.device !== 'a') fail(`B snapshotted over A's lease (${moved?.message || 'no error'})`);
await st.fork(B.afs, 'b'); const sb = await snap(B, mb, s2);
if ((await st.leaseOf(B.afs, 'b')).device !== 'a') fail('B\'s fork took the lease');
await A.db.push(); await B.db.pull(); await B.db.push(); await A.db.pull();
for (const X of [A, B]) {
  const branches = await st.listBranches(X.afs), ids = branches.map((b) => b.id).sort();
  if (ids.join() !== [sa, sb].sort().join()) fail(`${X.device}'s branches: ${ids.join(', ')}, not ${sa} and ${sb}`);
  if (branches[0].fork !== null || branches[1].fork !== s2) fail(`${X.device}: the branches do not part at ${s2}`);
  for (const [id, mem] of [[s1, m0], [s2, m1], [sa, ma], [sb, mb]]) {
    const { chunks } = await st.loadSnapshot(X.afs, id);
    for (const [i, d] of chunks) if (Buffer.compare(Buffer.from(d), Buffer.from(mem[i].data))) fail(`${X.device}: snapshot ${id}'s chunk ${i} is not what was written`);
  }
  const heads = Object.fromEntries((await X.afs.kv.list('machine:head:')).map((h) => [h.key, h.value]));
  if (heads['machine:head:a'] !== sa || heads['machine:head:b'] !== sb) fail(`${X.device}'s heads: ${JSON.stringify(heads)}`);
  const log = await (X.afs.getDatabase().prepare("SELECT count(*) AS n FROM tool_calls WHERE name = 'snapshot'")).get();
  if (log.n !== 4) fail(`${X.device}'s log has ${log.n} snapshots, not 4`);
}
const hs = await st.heads(A.afs);
if (hs.find((h) => h.device === 'a')?.lease !== true || hs.find((h) => h.device === 'b')?.fork !== true) fail(`heads: ${JSON.stringify(hs)}`);
const back = await st.claimLease(B.afs, 'b');
if (back.head !== sa || (await st.whereNow(B.afs)) !== sa) fail(`B took the lease back at ${back.head}, not at A's newest ${sa}`);
console.log(`the lease: B, told the machine moved to a, forked; then took it back, at a's ${sa}`);
console.log(`two devices from ${s2}: both branches (${sa} by a, ${sb} by b) in both files, every chunk as written, the log whole`);

// ---- an app's saves (S1) on both devices: one file saved on both is one row, the last push's; the others all kept ----
const e = new TextEncoder(), saved = async (X) => (await st.readSaves(X.afs, 'game')).map((f) => `${f.name}=${new TextDecoder().decode(f.data)}`).join(' ');
await st.writeSave(A.afs, 'game', 'pls/runs.txt', e.encode('1'), 'test a'); await A.db.push(); await B.db.pull();
if ((await saved(B)) !== 'pls/runs.txt=1') fail(`B's saves after A's first: ${await saved(B)}`);
await st.writeSave(A.afs, 'game', 'pls/runs.txt', e.encode('2'), 'test a'); await st.writeSave(A.afs, 'game', 'pls/notes/a.txt', e.encode('a'), 'test a');
await st.writeSave(B.afs, 'game', 'pls/runs.txt', e.encode('3'), 'test b'); await st.writeSave(B.afs, 'game', 'game/b.txt', e.encode('b'), 'test b');
await A.db.push(); await B.db.pull(); await B.db.push(); await A.db.pull();
const want = 'game/b.txt=b pls/notes/a.txt=a pls/runs.txt=3';
for (const X of [A, B]) if ((await saved(X)) !== want) fail(`${X.device}'s saves: ${await saved(X)}, not ${want}`);
console.log(`an app's saves on both devices: ${want} in both files (runs.txt saved on both: the last push's)`);

// ---- an S0 file, its inodes numbered by AgentFS, into a replica ----
const old = await AgentFS.open({ path: `${dir}/s0.db` }), s0 = '20261128T000000-5005e0', z = (b) => new Response(new Blob([b]).stream().pipeThrough(new CompressionStream('gzip'))).arrayBuffer();
const mem0 = memory(9).slice(0, 8), list = [];   // written as S0 wrote it: through the SDK, which numbers the inodes itself
for (const c of mem0) { const h = await st.sha256(c.data); list.push([c.index, h]); await old.fs.writeFile(`/machine/chunks/${h}`, Buffer.from(await z(c.data))); }
await old.fs.writeFile('/machine/image.json', Buffer.from(JSON.stringify({ digest: 'sha256:test', name: 'test' })));
await old.fs.writeFile(`/machine/snapshots/${s0}.json`, Buffer.from(JSON.stringify({ id: s0, parent: null, created: '2026-11-28T00:00:00.000Z', host: 'S0', pc: '0x2000', pages: 4096, side: [], screen: '', chunks: list })));
await old.kv.set('machine:head', s0);
const n = await st.importState(A.afs, old);
await A.db.push(); await B.db.pull();
if (n !== 1 || !(await st.loadSnapshot(B.afs, s0))) fail(`the S0 file's snapshot ${s0} did not reach B`);
console.log(`an S0 file's snapshot imported into a, pulled by b: ${s0}`);
await A.db.close(); await B.db.close(); await old.close();
console.log('ok');
