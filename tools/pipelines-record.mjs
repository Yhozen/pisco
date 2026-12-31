// SPDX-License-Identifier: GPL-2.0-or-later
// Records of pipelines (docs/spec/shaders.md#the-pipelines-record), several runs' made into one, as a recipe ships them:
//   node tools/pipelines-record.mjs <record>... [--shaders <folder>] > pipelines.txt
// A record comes from a run of ours (PIPELINES=<file> node tools/run-chrome.mjs ...) or from a player's page
// (swSavePipelines() in the console). A pipeline in several has the frames of all, and the lowest first frame.
// --shaders <folder>: that folder's translations (<digest>.wgsl and .json, an image's `shaders`): each shader of the
// record without both is named on stderr with how many pipelines need it, most first. The page makes no pipeline of
// such a shader ahead, so a record is worth nothing on a first visit without them.
//
// A record is digests and pipeline state only, and this passes nothing else on: a first line that is another, a line
// that is no pipeline, a last line that was cut, a module that is not named by a digest, or a text of any other kind in a
// descriptor ends it, with the file and the line, and nothing is written. (The page is lenient: it passes over such a line.)
// Two things it cannot tell. Which app a record is of: it has no name. And a page's record holds its earlier visits, so
// that of a run and a later one's of the same page count the same frames twice: only the order by use changes.
import fs from 'node:fs'; import path from 'node:path';
import { RECORD, PipelineRecord, stageNames, parseName } from '../web/gpu/pipelines.js';

export const MOST = 16384, MADE = 8192;   // (the lines of a record, and how many of them the page makes: pipelines.js)
const NAME = /^[0-9a-f]{32}(\+[0-9a-f]{32})?(\|[a-z](=[\w.:,~=-]+)?)*$/, NO_OUTPUT = 'none';
// (a descriptor's other strings are WebGPU's words, and an entry point's name; its fields', words too)
const odd = (v, at = '') => (typeof v === 'string' ? (at === 'module' || /^[\w-]{1,64}$/.test(v) ? null : v) : v && typeof v === 'object' ? Object.entries(v).reduce((bad, [k, x]) => bad ?? (/^\w{1,64}$/.test(k) ? odd(x, k) : k), null) : null);
const namesOf = (key) => stageNames(key).filter((n) => n !== NO_OUTPUT);
// what is wrong with a record's text: [line, why], null: nothing
export function fault(text) {
  const lines = text.split('\n'); if (lines[0].trim() !== RECORD) return [1, `not "${RECORD}"`];
  for (let i = 1; i < lines.length - 1; i++) {
    const m = /^\d+ \d+ (\{.*\})\s*$/.exec(lines[i]); let d = null; try { d = m && JSON.parse(m[1]); } catch { /* said below */ }
    if (!d?.vertex === !d?.compute) return [i + 1, 'no pipeline: <frames> <first> <its descriptor as JSON>'];   // (a draw's or a compute one)
    const modules = d.compute ? [d.compute.module] : [d.vertex.module, ...(d.fragment ? [d.fragment.module] : [])], bad = modules.find((n) => (d.compute || n !== NO_OUTPUT) && !NAME.test(n));
    if (bad !== undefined || modules.length !== stageNames(m[1]).length) return [i + 1, `a module that is not named by its shader's digest: ${String(bad).slice(0, 80)}`];
    const text = odd(d); if (text !== null) return [i + 1, `more than a pipeline's state: ${text.slice(0, 80)}`];
  }
  return lines.at(-1) === '' ? null : [lines.length, 'the last line has no end: the file was cut'];
}
// texts: [a name to say, the record's text]
export function merge(texts) {
  const all = new PipelineRecord();
  for (const [name, text] of texts) { const f = fault(text); if (f) throw new Error(`${name}: line ${f[0]}: ${f[1]}`); all.add(PipelineRecord.parse(text)); }
  const kept = all.sorted(MOST), shaders = new Map();
  for (const [key] of kept) for (const d of new Set(namesOf(key).map((n) => parseName(n)[0]))) shaders.set(d, (shaders.get(d) ?? 0) + 1);
  return { text: all.text(MOST), pipelines: kept.length, left: all.size - kept.length, shaders };
}
// the shaders that lack a translation, [digest, pipelines], most needed first. has(file name). joined: those with a geometry
// shader in them, which no builder makes: a page that ran the app has them, and their files are read as the others'
export function lacking(shaders, has) {
  const out = { shaders: [], joined: [] };
  for (const [d, n] of [...shaders].sort((a, b) => b[1] - a[1] || (a[0] < b[0] ? -1 : 1))) if (!has(`${d}.wgsl`) || !has(`${d}.json`)) (d.includes('+') ? out.joined : out.shaders).push([d, n]);
  return out;
}

if (process.argv[1] && path.resolve(process.argv[1]) === path.resolve(new URL(import.meta.url).pathname)) {
  const files = process.argv.slice(2), i = files.indexOf('--shaders'), folder = i >= 0 ? files.splice(i, 2)[1] : null;
  if (!files.length || (i >= 0 && !folder)) { console.error('usage: node tools/pipelines-record.mjs <record>... [--shaders <folder>] > pipelines.txt'); process.exit(2); }
  try {
    const r = merge(files.map((f) => [f, fs.readFileSync(f, 'utf8')])), there = folder && new Set(fs.readdirSync(folder));
    process.stdout.write(r.text);
    console.error(`${r.pipelines} pipelines of ${r.shaders.size} shaders from ${files.length} record${files.length === 1 ? '' : 's'}${r.left ? `; the ${r.left} least used left out, over ${MOST}` : ''}${r.pipelines > MADE ? `; the page makes the ${MADE} most used` : ''}`);
    if (there) {
      const l = lacking(r.shaders, (f) => there.has(f)), list = (what, x) => { if (x.length) console.error(`${x.length} ${what}:\n${x.map(([d, n]) => `  ${d} ${n}`).join('\n')}`); };
      list('shaders have no translation there (each with the pipelines that need it)', l.shaders); list('joined to a geometry shader have none there: a page that ran the app has them', l.joined);
      if (!l.shaders.length) console.error('every other shader has its translation there');
    }
  } catch (e) { console.error(e.message); process.exitCode = 1; }
}
