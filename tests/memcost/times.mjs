// SPDX-License-Identifier: GPL-2.0-or-later
// times.mjs <exe> <rounds> <native checksums file> <a.wasm> [b.wasm ...]: runs each build of the benchmark title
// <rounds> times, interleaved, and prints each workload's best time and its ratio to the first build's.
// NODE_FLAGS: flags for node, e.g. --no-liftoff. Each workload's loop is entered once and V8 does not replace a
// running wasm function, so by default the loop runs in the code of V8's baseline compiler (Liftoff) to its end;
// --no-liftoff compiles every function with the optimising one (TurboFan) first, what a function called often gets.
import { spawnSync } from 'node:child_process';
import { readFileSync } from 'node:fs';
import { basename } from 'node:path';
const [exe, rounds, wantFile, ...mods] = process.argv.slice(2);
const want = readFileSync(wantFile, 'utf8').match(/checksum [0-9a-f]+/g).join(' ');
const best = {}, names = [], flags = (process.env.NODE_FLAGS || '').split(' ').filter(Boolean);
for (let r = 0; r < +rounds; r++) for (const m of mods) {
  const out = spawnSync('node', [...flags, 'web/run-node.mjs', m, exe], { encoding: 'utf8' });
  const text = out.stdout + out.stderr, rows = [...text.matchAll(/^(.*?)  (\d+) ms  checksum ([0-9a-f]+)$/gm)];
  if (rows.map((x) => 'checksum ' + x[3]).join(' ') !== want) { console.error(`${m}: checksums differ from native\n${text}`); process.exit(1); }
  for (const [, name, ms] of rows) { if (!names.includes(name)) names.push(name); const k = m + '|' + name; best[k] = Math.min(best[k] ?? Infinity, +ms); }
}
const short = names.map((n) => n.split(/\s+/)[0]);
console.log('build'.padEnd(22) + short.map((s) => s.padStart(14)).join(''));
for (const m of mods) console.log(basename(m, '.wasm').padEnd(22) + names.map((n) => {
  const t = best[m + '|' + n], b = best[mods[0] + '|' + n]; return `${t} (${(t / b).toFixed(2)})`.padStart(14); }).join(''));
console.log(`every build's checksums equal native's; ms, best of ${rounds}, (ratio to ${basename(mods[0], '.wasm')})${flags.length ? '; node ' + flags.join(' ') : ''}`);
