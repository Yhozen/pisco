// SPDX-License-Identifier: GPL-2.0-or-later
// tools/state.mjs: what a machine's state file (web/state.mjs) holds.
//   node tools/state.mjs <file> [--json]   its image, its size and its snapshots as a tree by their parents, the one a
//                                           run goes on from marked (SW_SNAPSHOT_AT=<id>: another)
import fs from 'node:fs'; import path from 'node:path';
import { listSnapshots, readJSON, snapshotTree, useBuffer } from '../web/state.mjs';
const npm = process.env.PISCO_NPM || new URL('../out/npm/node_modules/', import.meta.url).href;
const argv = process.argv.slice(2).filter((x) => x !== '--json'), json = argv.length < process.argv.length - 2, [file] = argv;
if (!file || argv.length > 1) { console.error('usage: node tools/state.mjs <file> [--json]'); process.exit(2); }
if (!fs.existsSync(file)) { console.error(`${file}: no such file`); process.exit(1); }
const { AgentFS } = await import(npm + 'agentfs-sdk/dist/index_node.js');
useBuffer((u8) => Buffer.from(u8.buffer, u8.byteOffset, u8.length));
const size = ['', '-wal'].reduce((n, x) => n + (fs.existsSync(file + x) ? fs.statSync(file + x).size : 0), 0);
const afs = await AgentFS.open({ path: path.resolve(file) });
const image = await readJSON(afs, '/machine/image.json'), list = await listSnapshots(afs), head = (await afs.kv.get('machine:head')) || null;
await afs.close();
if (json) { console.log(JSON.stringify({ file, size, image, head, snapshots: list }, null, 1)); process.exit(0); }
const MiB = (n) => `${(n / 1048576).toFixed(1)} MiB`;
console.log(`${file}: ${MiB(size)}, ${image ? `the state of ${image.name || 'an image'} (${image.digest})` : 'no image yet'}, ${list.length} snapshot${list.length === 1 ? '' : 's'}`);
for (const [x, depth] of snapshotTree(list))
  console.log(`${x.id === head ? '*' : ' '} ${'  '.repeat(depth)}${x.parent ? '└ ' : '● '}${x.id}  ${x.created.replace('T', ' ').replace(/\..*/, '')} UTC  ${x.host}${x.auto ? ' (autosave)' : ''}  ${MiB(x.chunks * (x.chunk || 65536))} of memory`);
if (head) console.log(`* the last taken: SW_STATE=${file} goes on from it`);
