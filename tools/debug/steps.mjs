// SPDX-License-Identifier: GPL-2.0-or-later
// The steps of a test (docs/debug-runs.md#a-kit): a file that says what to run, in order, each a debug run with the launcher.
//   { "name": "<the test's name>",
//     "holds": { "<word>": "<a file or a folder, from this file's folder>" },   what a kit carries: {<word>} in a step is its place
//     "steps": [{ "name": "...", "run" | "check" | "outside": [...], ... }] }
// A step is one of
//   "run": [<image> | <app.wasm>, <exe>, arguments]   an app on the native host, recorded (tools/debug.mjs run)
//   "check": [the same]                               the app "times" times, right each time the lines "lines" finds of what it
//                                                     printed are those of the file "expect" (check.mjs); not recorded
//   "outside": [<program>, arguments]                 a program of that computer: the real game, to compare with
// and may have
//   "each": { "<word>": ["1", "0", "0", "1"] }   the step once for each value, in that order: {<word>} is the value, and a tag
//   "on": "win32" | ["darwin", "linux"]          only on those systems (Node's names for them)
//   "tags", "marks", "add": { name: value }      as --tag, --mark and --add of tools/debug.mjs run
//   "env": { name: value }                       the environment of the host or of the program (SW_WINDOW, SW_GPU_BACKEND)
//   "environ": { name: value }                   the app's own environment (SW_ENVIRON)
//   "most": <seconds>                            it is ended when it takes longer (of a check: each time)
//   "level": "run" | "gpu"                       how much a "run" records, as --level of tools/debug.mjs run
//   "part": { "from-mark", "to-mark", "last" }   the part of a run its figures are read of: between two of its marks, or the
//                                                seconds before one (a benchmark's flight, without the loading before it)
//   "cwd": <folder>                              where an outside program runs (made when it is not there)
//   "copies": { "<a place in {temp}>": <from> }  files or folders put there before it starts: a game's settings, in a home of its own
// {temp} is a folder made for one run of a step and removed after it: where it saves, what it writes down. It is made beside the
// runs (<runs>/.temp/): nothing of a step is put outside of the folder its runs are kept in.
import fs from 'node:fs'; import os from 'node:os'; import path from 'node:path'; import zlib from 'node:zlib'; import { fileURLToPath } from 'node:url';
import { tagsOf } from '../../web/gpu/debug-run.mjs'; import { runName } from '../../web/debug/names.js'; import { said } from '../debug-run.mjs';
import { added, launch, marked } from './launch.mjs'; import { answered } from './send.mjs';

const WORD = /^[a-z][a-z0-9-]{0,31}$/, NAME = /^[a-z0-9][a-z0-9-]{0,31}$/, SYSTEMS = ['darwin', 'win32', 'linux'], KINDS = ['run', 'check', 'outside'], OURS = ['kit', 'session', 'step', 'temp'];
// What a run records (docs/debug-runs.md, "Levels"): "run", each frame's time and the counters; "gpu", how busy the GPU and
// the host's threads were too, which the native host measures with SW_GPU_LOAD. `env` with the level's own variables
// (a level adds and takes nothing away: SW_GPU_LOAD=2 stays, and "run" with the variable set records the load too. What is
// set to less than the level needs, 0 or a word, is the level's 1)
export const LEVELS = ['run', 'gpu'], levelEnv = (level, env = {}) => (level === 'gpu' && !(+env.SW_GPU_LOAD >= 1) ? { ...env, SW_GPU_LOAD: '1' } : env);
const MAY = ['name', ...KINDS, 'times', 'expect', 'lines', 'each', 'on', 'tags', 'marks', 'add', 'env', 'environ', 'most', 'cwd', 'copies', 'part', 'level'];
const checker = fileURLToPath(new URL('./check.mjs', import.meta.url)), runNode = fileURLToPath(new URL('../../web/run-node.mjs', import.meta.url));
const isMap = (x) => !!x && typeof x === 'object' && !Array.isArray(x), texts = (x) => Array.isArray(x) && x.length > 0 && x.every((s) => typeof s === 'string');
const textMap = (x) => isMap(x) && Object.values(x).every((s) => typeof s === 'string');
// {word} in a text is that word's value; a word nobody gave is an error. What was put in is not read again for words: a value,
// or the folder a kit lies in, may hold a "{" of its own
const fill = (text, values) => text.replace(/\{([a-z][a-z0-9-]*)\}/g, (all, w) => { if (Object.hasOwn(values, w)) return values[w]; throw new Error(`{${w}} is nothing it holds, no word of its "each", and not {temp}`); });
const filled = (x, values) => (typeof x === 'string' ? fill(x, values) : Array.isArray(x) ? x.map((y) => filled(y, values)) : isMap(x) ? Object.fromEntries(Object.entries(x).map(([k, v]) => [k, filled(v, values)])) : x);

// The steps file, read and found right: { file, name, holds: { word: its path }, steps }. What is wrong in it is said with its step
export function planOf(file) {
  const dir = path.dirname(path.resolve(file)), bad = (why) => { throw new Error(`${file}: ${why}`); }; let plan;
  try { plan = JSON.parse(fs.readFileSync(file, 'utf8')); } catch (e) { bad(e.message); }
  if (!isMap(plan) || !NAME.test(plan.name ?? '')) bad('"name": small letters, digits and "-", 32 at most');
  for (const k of Object.keys(plan)) if (!['name', 'holds', 'steps'].includes(k)) bad(`"${k}": it has "name", "holds" and "steps"`);
  if (plan.holds !== undefined && !textMap(plan.holds)) bad('"holds": { "<word>": "<a file or a folder>" }');
  const holds = {}; for (const [word, from] of Object.entries(plan.holds ?? {})) {
    if (!WORD.test(word) || OURS.includes(word)) bad(`"holds": "${word}" is no word for a thing held (small letters, digits and "-"; not ${OURS.join(', ')})`);
    holds[word] = path.resolve(dir, from); if (!fs.existsSync(holds[word])) bad(`"holds": ${word}: ${holds[word]} is not there`);
  }
  if (!Array.isArray(plan.steps) || !plan.steps.length) bad('"steps": at least one');
  const names = new Set();
  for (const [i, s] of plan.steps.entries()) {
    const wrong = (why) => bad(`step ${i + 1}${typeof s?.name === 'string' ? ` ("${s.name}")` : ''}: ${why}`); if (!isMap(s)) wrong('a step is { "name": ..., "run" | "check" | "outside": [...] }');
    if (typeof s.name !== 'string' || !s.name || s.name.length > 64 || s.name.includes(',')) wrong('"name": up to 64 characters, no comma'); if (names.has(s.name)) wrong('another step has this name'); names.add(s.name);
    for (const k of Object.keys(s)) if (!MAY.includes(k)) wrong(`"${k}" is nothing a step has (${MAY.join(', ')})`);
    const kinds = KINDS.filter((k) => Object.hasOwn(s, k)); if (kinds.length !== 1 || !texts(s[kinds[0]])) wrong('one of "run", "check", "outside": what is started, word by word'); const [kind] = kinds;
    for (const k of ['times', 'expect', 'lines']) if (k in s && kind !== 'check') wrong(`"${k}" is a check's`);
    if (kind === 'check') { if (typeof s.expect !== 'string') wrong('a check has "expect": the file with the expected lines'); if ('times' in s && !(Number.isInteger(s.times) && s.times >= 1 && s.times <= 1000)) wrong('"times": 1 to 1000'); if ('lines' in s) { try { new RegExp(s.lines); } catch (e) { wrong(`"lines": ${e.message}`); } } }
    if ('cwd' in s && (kind !== 'outside' || typeof s.cwd !== 'string')) wrong('"cwd" is an outside program\'s folder'); if ('environ' in s && kind === 'outside') wrong('"environ" is an app\'s: an outside program has "env"');
    for (const k of ['tags', 'marks', 'add', 'env', 'environ', 'copies']) if (k in s && !textMap(s[k])) wrong(`"${k}": { "<name>": "<text>" }`);
    for (const to of Object.keys(s.copies ?? {})) if (!to || path.isAbsolute(to) || /^[A-Za-z]:/.test(to) || to.split(/[\\/]/).includes('..')) wrong(`"copies": "${to}" is no place in {temp}`);
    if (s.environ && s.env?.SW_ENVIRON !== undefined) wrong('"environ" or "env": { "SW_ENVIRON" }, not both');
    if ('most' in s && !(typeof s.most === 'number' && s.most > 0)) wrong('"most": seconds');
    if ('level' in s && (kind !== 'run' || !LEVELS.includes(s.level))) wrong(`"level": ${LEVELS.map((l) => `"${l}"`).join(' or ')}, of a "run"`);
    if ('part' in s) {
      const p = s.part, mark = (k) => p[k] === undefined || (typeof p[k] === 'string' && Object.hasOwn(s.marks ?? {}, p[k]));
      if (kind !== 'run' || !isMap(p) || !Object.keys(p).length || Object.keys(p).some((k) => !['from-mark', 'to-mark', 'last'].includes(k)) || !mark('from-mark') || !mark('to-mark') || !(p.last === undefined || (typeof p.last === 'number' && p.last > 0))) wrong('"part": { "from-mark", "to-mark": one of its "marks"; "last": seconds }, of a "run"');
    } const on = [s.on ?? SYSTEMS].flat(); if (!on.length || on.some((x) => !SYSTEMS.includes(x))) wrong(`"on": ${SYSTEMS.join(', ')}`);
    if ('each' in s && (!isMap(s.each) || !Object.keys(s.each).length || Object.values(s.each).some((v) => !texts(v)))) wrong('"each": { "<word>": ["<value>", ...] }');
    for (const w of Object.keys(s.each ?? {})) if (!WORD.test(w) || OURS.includes(w) || Object.hasOwn(holds, w) || Object.hasOwn(s.tags ?? {}, w)) wrong(`"each": "${w}" is no word for it (small letters, digits and "-"; not ${OURS.join(', ')}, nothing held, none of its tags)`);
    for (const t of Object.keys(s.tags ?? {})) if (OURS.includes(t)) wrong(`"tags": ${t} is the launcher's own`);
    try { for (const l of launchesOf({ name: plan.name, holds, steps: [s] }, on[0])) { tagsOf(tagText({ kit: plan.name, session: '20261230-141502', ...l.tags })); l.marks.map(marked); l.add.map(added); } } catch (e) { wrong(e.message); }
  }
  return { file: path.resolve(file), name: plan.name, holds, steps: plan.steps };
}
const tagText = (tags) => Object.entries(tags).map(([k, v]) => `${k}=${v}`).join(',');
// What a plan starts on a system, in order: a step once, or once for each value of its "each" (the first word turns slowest).
// `temp`: the folder {temp} is for one of them; without it {temp} stays as it is written
export function launchesOf(plan, system = process.platform, temp = '{temp}') {
  return plan.steps.filter((s) => [s.on ?? SYSTEMS].flat().includes(system)).flatMap((s) => {
    const kind = KINDS.find((k) => Object.hasOwn(s, k)), turns = Object.entries(s.each ?? {}).reduce((all, [w, values]) => all.flatMap((one) => values.map((v) => ({ ...one, [w]: v }))), [{}]);
    return turns.map((each) => {
      const values = { ...plan.holds, ...each, temp }, f = (x) => filled(x, values), pairs = (x) => Object.entries(f(x ?? {})).map(([k, v]) => `${k}=${v}`);
      return {
        step: s.name, kind, each, command: f(s[kind]), tags: { step: s.name, ...f(s.tags ?? {}), ...each }, env: f(s.env ?? {}), level: s.level ?? 'run', environ: f(s.environ ?? {}), marks: pairs(s.marks), add: pairs(s.add),
        most: s.most ?? 0, ...(s.cwd ? { cwd: f(s.cwd) } : {}), ...(s.copies ? { copies: f(s.copies) } : {}), ...(s.part ? { part: { fromMark: s.part['from-mark'] ?? null, toMark: s.part['to-mark'] ?? null, last: s.part.last ?? null } } : {}), ...(kind === 'check' ? { times: s.times ?? 1, expect: f(s.expect), lines: s.lines ?? null } : {}),
      };
    });
  });
}
const lastOf = (folder, pattern) => { try { return zlib.gunzipSync(fs.readFileSync(path.join(folder, 'files', 'log.txt.gz'))).toString().split('\n').map((l) => l.split('\t').slice(2).join('\t')).filter((l) => pattern.test(l)).at(-1) ?? null; } catch { return null; } };

// A folder and all in it, gone: also one that holds a folder nothing may be written in (a game's own, copied as it was)
function removed(dir) {
  const open = (d) => { try { fs.chmodSync(d, 0o700); for (const e of fs.readdirSync(d, { withFileTypes: true })) if (e.isDirectory()) open(path.join(d, e.name)); } catch {} };
  try { fs.rmSync(dir, { recursive: true, force: true, maxRetries: 5, retryDelay: 300 }); } catch { open(dir); fs.rmSync(dir, { recursive: true, force: true, maxRetries: 5, retryDelay: 300 }); }
}

// Runs the plan's steps, a debug run each, tagged kit, session and step. `only`: the names of the steps to run (none: all).
// What an app prints is in its run's log and not shown. A step is as it should be when its program ended with 0 in its time and
// every file it was to add is there. What goes wrong with one step is that step's: the others run. A signal to this program ends
// the step that runs and the steps after it (`stopped`). A place that gave no answer is not asked by the steps after: their runs
// are kept, and "send" sends them. Answers { session, results: [{ step, each, folder, code, signal, late, ok, line }], stopped,
// lingering: [the promises of launch, for the programs a step left behind] }
export async function runSteps({ plan, runs, places = [], only = [], system = process.platform, say = (s) => process.stderr.write(`${s}\n`), session = runName().slice(0, 15), start = launch, env = process.env }) {
  for (const name of only) if (!plan.steps.some((s) => s.name === name)) throw new Error(`no step "${name}" (the steps: ${plan.steps.map((s) => s.name).join(', ')})`);
  const pick = (all) => all.filter((l) => !only.length || only.includes(l.step)), todo = pick(launchesOf(plan, system)), results = [], quiet = { write() {} }; if (!todo.length) throw new Error(`${plan.file}: no step for ${system}`);
  const title = (l) => `${l.step}${Object.keys(l.each).length ? ` (${tagText(l.each).replaceAll(',', ', ')})` : ''}`, temps = path.join(runs, '.temp'), dead = new Set(), lingering = []; let stopped = null;
  say(`debug: ${plan.name}, session ${session}: ${todo.length} ${todo.length === 1 ? 'step' : 'steps'}${places.length ? `, sent to ${places.map((p) => p.name).join(', ')}` : ', kept here and sent nowhere'}`);
  for (const [i, shown] of todo.entries()) {
    say(`\n== ${i + 1} of ${todo.length}: ${title(shown)}`);
    const folder = path.join(runs, runName()); let r = { code: 1, signal: null, late: false }, line = null, temp = null;
    try {
      fs.mkdirSync(temps, { recursive: true }); temp = fs.mkdtempSync(path.join(temps, 'step-'));
      const l = pick(launchesOf(plan, system, temp))[i], tags = tagText({ kit: plan.name, session, ...l.tags });
      // (the level is of the environment the app gets: this computer's with the step's own over it, so SW_GPU_LOAD=2 of
      // either stays)
      const its = levelEnv(l.level, { ...env, ...l.env, ...(Object.keys(l.environ).length ? { SW_ENVIRON: Object.entries(l.environ).map(([k, v]) => `${k}=${v}`).join('\x1e') } : {}) });
      const command = l.kind === 'check' ? [process.execPath, checker, '--expect', l.expect, '--times', String(l.times), ...(l.lines ? ['--lines', l.lines] : []), ...(l.most ? ['--most', String(l.most)] : []), process.execPath, runNode, ...l.command] : l.command;
      // (what is copied keeps its times: a report of last month is no report of this run, tools/debug/launch.mjs's newest)
      for (const [to, from] of Object.entries(l.copies ?? {})) { fs.mkdirSync(path.dirname(path.join(temp, to)), { recursive: true }); fs.cpSync(from, path.join(temp, to), { recursive: true, preserveTimestamps: true }); }
      if (l.cwd) fs.mkdirSync(l.cwd, { recursive: true });
      const add = l.add.map((a) => added(a.replace(/=~(?=$|[\\/])/, `=${os.homedir()}`)));
      r = await start({ command, folder, outside: l.kind !== 'run', tags, marks: l.marks.map(marked), add, places, skip: [...dead], most: l.kind === 'check' ? 0 : l.most, part: l.part ?? null, cwd: l.cwd, env: l.kind === 'check' ? { ...its, SW_GPU: its.SW_GPU ?? 'native' } : its, say, out: quiet, err: quiet });
      if (r.lingering) lingering.push(r.lingering);
      for (const sent of r.sent ?? []) if (sent.left && !answered(sent.why) && !dead.has(sent.place)) { dead.add(sent.place); say(`debug: ${sent.place} gives no answer: the steps after this one are kept here and not sent there now`); }
      const lines = said(folder); line = l.kind === 'check' ? lastOf(folder, /^check: /) : l.kind === 'run' ? lines.find((x) => x.startsWith('  frames')) ?? null : null; line = (line ?? lines.at(-1)).trim();
      const end = JSON.parse(fs.readFileSync(path.join(folder, 'files', 'end.json'), 'utf8')); if (r.code !== 0 || r.late) for (const x of end.last ?? []) say(`   | ${x}`);
      // (a file the step was to bring and did not: the step is not as it should be, though its program ended with 0)
      const absent = add.map((x) => x.name).filter((n) => !end.added.includes(n)); if (absent.length) { r = { ...r, absent }; line = `without ${absent.join(', ')}; ${line}`; }
    } catch (e) { r = { ...r, code: r.code || 1 }; line = `it did not run: ${e.message}`; }
    if (temp) { try { removed(temp); } catch (e) { say(`debug: ${temp} is not removed: ${e.message}`); } }
    const ok = r.code === 0 && !r.late && !r.absent; say(`${ok ? 'ok    ' : 'FAILED'} ${title(shown)}: ${line}`); results.push({ step: shown.step, each: shown.each, title: title(shown), folder, code: r.code, signal: r.signal, late: r.late, ok, line, left: (r.sent ?? []).reduce((n, x) => n + x.left, 0) });
    if (r.interrupted) { stopped = r.interrupted; break; }
  }
  try { fs.rmdirSync(temps); } catch {}
  const failed = results.filter((x) => !x.ok).length, left = results.reduce((n, x) => n + x.left, 0);
  say(`\n== ${plan.name}, session ${session}: ${results.length - failed} of ${results.length} as they should be`); for (const x of results) say(`${x.ok ? 'ok    ' : 'FAILED'} ${x.title}: ${x.line}`);
  if (stopped) say(`debug: stopped by ${stopped}: ${todo.length - results.length} of its steps did not run`);
  if (left || dead.size) say('debug: not all of it is sent yet: "send" beside "run" sends the rest');
  return { session, results, stopped, lingering };
}
