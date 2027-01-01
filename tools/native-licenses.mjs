// SPDX-License-Identifier: GPL-2.0-or-later
// tools/native-licenses.mjs <target triple> <dxil-spirv's folder, or ''> <out file>: the licence notices of what is linked into the native
// host's add-on (crates/native-gpu's crates for that system, from Cargo's own copies) and into pisco-dxil beside it. They ask to go
// with the program: tools/build-native-gpu.sh writes the file beside the add-on, and pisco kit --native copies it with it.
// A fourth and fifth argument: another crate's folder and what it is called in the first line (tools/build-dxil-wasm.sh)
import { execFileSync } from 'node:child_process';
import fs from 'node:fs';
import path from 'node:path';
const [target, dxil, out, of = path.join(import.meta.dirname, '../crates/native-gpu'), what = "PISCO's native host (pisco-native-gpu) and into pisco-dxil"] = process.argv.slice(2);
if (!out) { console.error("tools/native-licenses.mjs <target triple> <dxil-spirv's folder, or ''> <out file>"); process.exit(2); }
const crate = path.resolve(of);
const meta = JSON.parse(execFileSync('cargo', ['metadata', '--locked', '--format-version', '1', '--filter-platform', target], { cwd: crate, encoding: 'utf8', maxBuffer: 1 << 28 }));
// what is linked: the normal dependencies from the add-on down, not those of a build script or a test
const nodes = new Map(meta.resolve.nodes.map((n) => [n.id, n])), seen = new Set(), todo = [meta.resolve.root];
for (let id; (id = todo.pop());) { if (seen.has(id)) continue; seen.add(id); for (const d of nodes.get(id).deps) if (d.dep_kinds.some((k) => k.kind === null)) todo.push(d.pkg); }
const notice = /^(licen[cs]e|copying|copyright|notice|unlicense)/i;
const texts = new Map();   // a text once, with all it is for
const add = (name, dir) => {
  const files = fs.readdirSync(dir, { withFileTypes: true }).filter((e) => e.isFile() && notice.test(e.name)).map((e) => path.join(dir, e.name)).sort();
  for (const f of files) { const t = fs.readFileSync(f, 'utf8').replace(/\r\n/g, '\n').trim(); texts.set(t, [...(texts.get(t) ?? []), name]); }
  return files.length > 0;
};
const none = [], list = [];
for (const p of meta.packages.filter((p) => seen.has(p.id) && p.id !== meta.resolve.root).sort((a, b) => (a.name < b.name ? -1 : 1))) {
  const name = `${p.name} ${p.version}`; list.push(`${name}: ${p.license ?? 'see its file'}${p.repository ? `, ${p.repository}` : ''}`);
  if (!add(name, path.dirname(p.manifest_path))) none.push(name);
}
if (dxil) {
  // its own, and each library's it is made of (its submodules)
  const walk = (dir, depth) => {
    const name = `dxil-spirv${dir === dxil ? '' : `: ${path.relative(dxil, dir)}`}`;
    if (add(name, dir)) list.push(`${name}, https://github.com/HansKristian-Work/dxil-spirv`);
    if (depth > 0) for (const e of fs.readdirSync(dir, { withFileTypes: true })) if (e.isDirectory() && !/^(\.git|build.*|test.*|reference)$/.test(e.name)) walk(path.join(dir, e.name), depth - 1);
  };
  walk(dxil, 3);
}
const line = '-'.repeat(100);
fs.writeFileSync(out, `What is linked into ${what}, and its licences.\n\n${list.join('\n')}\n${none.length ? `\nTheir packages carry no licence file; the licence is the one named above: ${none.join(', ')}\n` : ''}`
  + [...texts].map(([t, who]) => `\n${line}\n${who.join(', ')}\n${line}\n\n${t}\n`).join(''));
console.log(`${out}: ${list.length} parts, ${texts.size} texts, ${none.length} without a file of their own`);
