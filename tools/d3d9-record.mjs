// SPDX-License-Identifier: GPL-2.0-or-later
// Direct3D 9 pipelines a run drew with, as a recipe ships them (docs/spec/shaders.md#direct3d-9s-record): one record out
// of the logs of any number of runs with SW_D3D9_PIPELINES=1, and of records written before:
//   node tools/d3d9-record.mjs <log or record>... > pipelines.txt
// A pipeline is written once, in the order met; so is a stage, and one no pipeline has is left out.
import fs from 'node:fs';

export function merge(texts) {
  let head = null; const stages = new Map(), pipes = new Set(), out = [], tail = [];
  for (const text of texts) {
    const lines = text.split(/\r?\n/).map((l) => l.replace(/^(?:pisco: )?d3d9 record: /, '')), at = lines.findIndex((l) => l.startsWith('pisco d3d9 pipelines '));
    if (at < 0) throw new Error('no record in it (a run with SW_D3D9_PIPELINES=1 logs one as it ends)');
    head ??= lines[at]; if (lines[at] !== head) throw new Error(`records of two versions: ${head} and ${lines[at]}`);
    // (a text may hold more than one run, two logs joined or a console kept over a reload: each header begins a
    // record of its own, whose pipelines count its own stages)
    let own = [];
    for (const l of lines.slice(at + 1)) {
      if (l.startsWith('pisco d3d9 pipelines ')) { if (l !== head) throw new Error(`records of two versions: ${head} and ${l}`); own = []; continue; }
      if (/^[vfs] /.test(l)) own.push(l);
      const m = /^p (\d+) (\d+) ([0-9a-f]+|-)$/.exec(l); if (!m) continue;
      const ids = [own[+m[1]], own[+m[2]]]; if (!ids[0] || !ids[1]) throw new Error(`a pipeline of a stage that is not there: ${l}`);
      const place = ids.map((s) => { if (!stages.has(s)) { stages.set(s, stages.size); out.push(s); } return stages.get(s); }), p = `p ${place.join(' ')} ${m[3]}`;
      if (!pipes.has(p)) { pipes.add(p); tail.push(p); }
    }
  }
  return { text: [head, ...out, ...tail].join('\n') + '\n', stages: stages.size, pipelines: pipes.size };
}

if (process.argv[1] && import.meta.url.endsWith(process.argv[1].split('/').pop())) {
  const files = process.argv.slice(2);
  if (!files.length) { console.error('usage: node tools/d3d9-record.mjs <log or record>... > pipelines.txt'); process.exit(2); }
  const r = merge(files.map((f) => { try { return fs.readFileSync(f, 'utf8'); } catch (e) { console.error(e.message); process.exit(1); } }));
  process.stdout.write(r.text); console.error(`${r.pipelines} pipelines of ${r.stages} stages`);
}
