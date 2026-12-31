// SPDX-License-Identifier: GPL-2.0-or-later
// node tools/debug-run.mjs [--from <s>] [--to <s>] [--last <s>] [--from-mark <name>] [--to-mark <name>] [--tag <name>=<value>] <folder>...:
// what debug runs (SW_DEBUG_RUN, docs/debug-runs.md) say of their frames, a run beside the other. --from and --to: seconds since the
// run began; --last: the last seconds of it, as for a benchmark that ends the app; --from-mark and --to-mark: the first moment of that
// name the launcher kept (tools/debug.mjs run --mark), and the first of the other after it; --last with an end is the seconds before
// that end. Without any of them, the part the run's launcher was given, if it was given one. A folder is one SW_DEBUG_RUN or the
// launcher wrote, one a collector keeps (tools/debug.mjs collect), or one `pnpm debug:runs pull` fetched (<run>/<label>); or a folder
// of such, which is all of them in the order they began. --tag: only the runs with that tag (a kit's session=...); more than once
import fs from 'node:fs'; import path from 'node:path'; import zlib from 'node:zlib'; import { fileURLToPath } from 'node:url';

// `most`: the bytes its samples may unpack to in all. A collector reads what anybody who reaches it sent, in its own process: a
// run made to unpack to more than it can hold is not read there
export function readRun(folder, { most = Infinity } = {}) {
  const json = (name) => { const f = path.join(folder, 'files', name); return fs.existsSync(f) ? JSON.parse(fs.readFileSync(f, 'utf8')) : null; }, d = path.join(folder, 'samples');
  const start = json('start.json'); if (start?.format !== 'pisco-debug-run') throw new Error(`${folder}: no debug run (files/start.json)`); if (start.version !== 1) throw new Error(`${folder}: a run of version ${start.version}: this reads version 1`);
  // (a run may be anybody's who reaches a collector: a sample that unpacks to more than any recorder writes is not read)
  let left = most;
  const unpacked = (n) => { try { const raw = zlib.gunzipSync(fs.readFileSync(path.join(d, n)), { maxOutputLength: Math.max(1, Math.min(64 << 20, left)) }); left -= raw.length; return raw; } catch (e) { throw e.code === 'ERR_BUFFER_TOO_LARGE' ? new Error(`${folder}: its samples unpack to more than ${Math.min(64 << 20, most)} bytes: not read${most === Infinity ? '' : ` here (node tools/debug-run.mjs ${folder} reads it)`}`) : e; } };
  const samples = fs.existsSync(d) ? fs.readdirSync(d).filter((n) => /^\d{6}\.json\.gz$/.test(n)).sort().map((n) => JSON.parse(unpacked(n))) : [];
  return { folder, start, gpu: json('gpu.json'), machine: json('machine.json'), end: json('end.json'), samples };
}
// each frame as { at, ms }: when it was there (ms since the run began), and how long after the one before. of: 'frames' the app gave, or 'shown' in the window
export const framesOf = (run, of = 'frames') => run.samples.flatMap((s) => { let at = s[of]?.from ?? 0; return (s[of]?.each ?? []).map((t) => ({ at: at += t / 100, ms: t / 100 })); });
export function figures(frames) {
  const ms = frames.map((f) => f.ms).sort((a, b) => a - b), n = ms.length; if (!n) return null;
  const all = ms.reduce((a, b) => a + b, 0), slow = ms.slice(-Math.max(1, Math.round(n / 100))), part = (p) => ms[Math.min(n - 1, Math.floor(n * p))];
  return { frames: n, seconds: all / 1000, fps: 1000 * n / all, low: 1000 * slow.length / slow.reduce((a, b) => a + b, 0), p50: part(0.5), p95: part(0.95), p99: part(0.99), longest: ms[n - 1] };
}
// (last: the seconds before `to`, or before the last frame when no end is given)
export function within(frames, { from = 0, to = Infinity, last = null }) {
  if (last !== null) from = Math.max(from, (to < Infinity ? to : (frames.at(-1)?.at ?? 0) / 1000) - last);
  const ms = (s) => (Number.isFinite(s) ? Math.round(s * 1e6) / 1e3 : s);   // (to the µs: 0.4 - 0.1 is not 0.3 as a computer counts)
  return frames.filter((f) => f.at - f.ms >= ms(from) && f.at <= ms(to));
}

// How busy the GPU and the host's threads were (a run of level "gpu": its samples have total.load), of the samples that hold
// the time from `from` to `to` (s): { from, to (s: where the first and the last of them begin and end), seconds (of those
// counted: less than to - from when one between them is not there), frames, page (ms its own thread was busy), gpu: { busy
// (ms), submissions } or null, thread: { what: ms } }, or null. A sample is counted whole: what it says is of its ten seconds,
// not of a part of them. One that follows a lost sample is left out, since what it adds to the one before is more than its
// own time
export function loadOf(run, { from = 0, to = Infinity } = {}) {
  const sum = { from: null, to: 0, seconds: 0, frames: 0, page: 0, gpu: null, thread: {} }; let was = null, n = 0;
  for (const s of run.samples) {
    const is = s.total?.load, before = s.n === n + 1 ? was : undefined; was = is ?? null; n = s.n;
    if (!is || before === undefined || s.to / 1000 <= from || s.from / 1000 >= to) continue;
    sum.from ??= s.from / 1000; sum.to = s.to / 1000; sum.seconds += (s.to - s.from) / 1000; sum.frames += s.frames?.each?.length ?? 0; sum.page += s.page ?? 0;
    if (is.gpu) { sum.gpu ??= { busy: 0, submissions: 0 }; sum.gpu.busy += is.gpu.busy - (before?.gpu?.busy ?? 0); sum.gpu.submissions += is.gpu.submissions - (before?.gpu?.submissions ?? 0); }
    for (const [k, v] of Object.entries(is.thread ?? {})) sum.thread[k] = (sum.thread[k] ?? 0) + v - (before?.thread?.[k] ?? 0);
  }
  return sum.from === null ? null : sum;
}
// The part of a run the marks name, as { from, to } in seconds; a mark the run has not is an error. From a mark to the same
// mark: to the next time it came
export function between(run, { fromMark = null, toMark = null }) {
  const marks = run.end?.marks ?? [], first = (name, after = -Infinity) => { const m = marks.find((x) => x.name === name && (name === fromMark && after > -Infinity ? x.at > after : x.at >= after)); if (!m) throw new Error(`${run.folder}: no mark "${name}"${after > -Infinity ? ' after the first' : ''} (its marks: ${[...new Set(marks.map((x) => x.name))].join(', ') || 'none'})`); return m.at; };
  const from = fromMark === null ? null : first(fromMark), to = toMark === null ? null : first(toMark, from ?? -Infinity);
  return { ...(from === null ? {} : { from: from / 1000 }), ...(to === null ? {} : { to: to / 1000 }) };
}
// A run's marks as they are said, in their order: each with its time; a name that came more than three times once, with its
// first time, its last and how often
function marksOf(marks) {
  const t = (m) => `${(m.at / 1000).toFixed(1)} s`, of = (name) => marks.filter((m) => m.name === name), often = (name) => of(name).length > 3;
  return marks.filter((m) => !often(m.name) || of(m.name)[0] === m).map((m) => (often(m.name) ? `${m.name} ${t(m)} to ${t(of(m.name).at(-1))} (${of(m.name).length} times)` : `${m.name} ${t(m)}`));
}
// The runs the folders name, in the order given: a folder that is no run is the runs in it, by when they began. `tags`: only those
// that have each of them
export function runsOf(folders, tags = {}) {
  const began = (d) => { try { const s = JSON.parse(fs.readFileSync(path.join(d, 'files', 'start.json'), 'utf8')); return s.format === 'pisco-debug-run' ? s : null; } catch { return null; } };
  const all = folders.flatMap((d) => {
    if (began(d)) return [d]; let names; try { names = fs.readdirSync(d); } catch (e) { throw new Error(`${d}: ${e.code === 'ENOENT' ? 'it is not there' : e.code === 'ENOTDIR' ? 'no folder' : e.message}`); }
    const inside = names.map((n) => path.join(d, n)).filter(began).sort((a, b) => String(began(a).began).localeCompare(String(began(b).began))); if (!inside.length) throw new Error(`${d}: no debug run (files/start.json), and none in it`);
    return inside;
  });
  return all.filter((d) => Object.entries(tags).every(([k, v]) => began(d).tags?.[k] === v));
}
// What a run says, in lines. Without a range, of the part its launcher was told the figures are of (tools/debug.mjs run --to-mark)
export function said(folder, range = {}, reading = {}) {
  const run = readRun(folder, reading), { start, gpu, end, machine } = run, last = run.samples.at(-1), n = (x, d = 1) => x.toFixed(d), own = !Object.keys(range).length && end?.part ? end.part : null;
  // (a run that ended before the marks of its own part came is read whole, and says so; a part asked for here must be there)
  let part = range, which = '';
  if (own) { try { part = { ...own, ...between(run, own) }; which = ` (${[own.fromMark && `from ${own.fromMark}`, own.last !== undefined && `the ${own.last} s`, own.toMark && `${own.last !== undefined ? 'before' : 'to'} ${own.toMark}`].filter(Boolean).join(' ')})`; } catch { part = {}; which = ' (the whole run: the marks of its part did not come)'; } } else part = { ...range, ...between(run, range) };
  const drawn = gpu ? `${gpu.name} (${gpu.backend}, ray queries: ${gpu.rays ? 'yes' : 'no'})` : start.outside ? 'a program of the computer\'s own' : 'it never opened its GPU', power = machine?.power ? `  on ${machine.power.source === 'ac' ? 'power' : 'its battery'}` : '';
  const lines = [`${start.app.name} ${start.app.version ?? ''}  ${Object.entries(start.tags).map(([k, v]) => `${k}=${v}`).join(' ')}  ${drawn}  ${start.computer.system}${start.page ? ', in a page' : ''}${power}  ${start.began}${start.outside || last?.last || (end && !last && !(end.left && gpu)) ? '' : '  (cut short)'}`];   // (cut short: its recorder did not end, so up to its last 10 s are not there; a page that was left before its first sample too)
  for (const of of ['frames', 'shown']) {
    const all = framesOf(run, of), f = figures(within(all, part));
    if (f) lines.push(`  ${of.padEnd(6)}${which} ${f.frames} in ${n(f.seconds)} s: ${n(f.fps)} a second, the slowest 1 % ${n(f.low)}; ms: half within ${n(f.p50, 2)}, 95 % ${n(f.p95, 2)}, 99 % ${n(f.p99, 2)}, the longest ${n(f.longest)}`);
    else if (all.length && Object.keys(part).length) lines.push(`  ${of.padEnd(6)}${which} none in the part asked for (the run has ${all.length}, to ${n(all.at(-1).at / 1000)} s)`);
  }
  // (the load is of the samples that hold the frames above: the same part, by the same end. Without frames there is no
  // "a frame" to say it of)
  const drew = within(framesOf(run), part), load = drew.length ? loadOf(run, { from: (drew[0].at - drew[0].ms) / 1000, to: drew.at(-1).at / 1000 }) : null;
  if (load?.frames) {
    const per = (ms) => n(ms / load.frames, 2), spans = Object.entries(load.thread).filter(([, v]) => v / load.frames >= 0.005).map(([k, v]) => `${k} ${per(v)}`), gap = load.to - load.from - load.seconds > 0.05;
    lines.push(`  load   ${n(load.from)} to ${n(load.to)} s${gap ? ` (${n(load.seconds)} s of it: a sample is lost)` : ''}, ${load.frames} frames, ms a frame: ${load.gpu ? `the GPU ${per(load.gpu.busy)} (${n(100 * load.gpu.busy / (load.seconds * 1000), 0)} % of the time) in ${n(load.gpu.submissions / load.frames)} submissions` : 'the GPU says no times'}; this thread ${per(load.page)}; the add-on's: ${spans.join(', ') || 'nothing'}`);
    const by = last?.total?.load?.by, all = last?.total?.load?.gpu?.busy;
    if (by?.length && all > 0) lines.push(`  the GPU's time by pipeline, whole run: ${by.slice(0, 6).map(([name, times, ms]) => `${n(100 * ms / all, 0)} % ${name} (${times} times)`).join('; ')}`);
    // (asked for, and the GPU has times, yet the run has none by pipeline: they are in the sample a run ends with)
    else if (+start.settings?.SW_GPU_LOAD >= 2 && load.gpu && !last?.last) lines.push('  the GPU\'s time by pipeline: not kept (it is in the sample a run ends with, and this run was ended from outside)');
  } else if (run.samples.some((s) => s.total?.load) && Object.keys(part).length) lines.push('  load   none in the part asked for');
  if (last) { const t = last.total, r = t.rays; lines.push(`  whole run: ${t.errors.count} errors, ${t.pipelines.made} pipelines (${t.pipelines.waits} waits, the longest ${t.pipelines.longest} ms)${r ? `, rays: ${r.built} structures built, ${r.updated} updated, ${r.tops} of instances` : ''}${last.memory.process == null ? `, the app's memory ${n(last.memory.app / 2 ** 30)} GiB` : `, ${n(last.memory.process / 2 ** 30)} GiB`}`); }
  if (end) lines.push(`  ended ${end.left ? 'when its page was left,' : end.stopped ? 'when it was stopped,' : end.late ? `by the launcher, which waits ${end.late} s,` : end.signal ? `by ${end.signal}` : `with ${end.code}`} after ${n(end.seconds)} s${end.marks.length ? `; marks: ${marksOf(end.marks).join(', ')}` : ''}${end.power && machine?.power && end.power.source !== machine.power.source ? `; at its end on ${end.power.source === 'ac' ? 'power' : 'its battery'}` : ''}`);
  // (what a run says of itself goes to a terminal: nothing in it moves the cursor or sets the window's title)
  return lines.map(plain);
}
// A line for a terminal: what a run holds (anybody's who reaches a collector) neither moves the cursor nor sets the window's title,
// in what is read of it and in what is said when it cannot be read
export const plain = (line) => String(line).replace(/[\x00-\x1f\x7f-\x9f]/g, '?');

if (process.argv[1] === fileURLToPath(import.meta.url)) {
  const range = {}, tags = {}, folders = [], a = process.argv.slice(2), usage = () => { console.error('node tools/debug-run.mjs [--from <s>] [--to <s>] [--last <s>] [--from-mark <name>] [--to-mark <name>] [--tag <name>=<value>] <folder>...'); process.exit(2); };
  while (a.length) {
    const x = a.shift(), m = /^--(from|to|last)$/.exec(x), k = /^--(from|to)-mark$/.exec(x);
    if (m) range[m[1]] = +a.shift(); else if (k) range[`${k[1]}Mark`] = a.shift() ?? usage(); else if (x === '--tag') { const t = /^([^=]+)=(.*)$/.exec(a.shift() ?? '') ?? usage(); tags[t[1]] = t[2]; } else if (x.startsWith('--')) usage(); else folders.push(x);
  }
  // (a part begins at one thing and ends at one)
  for (const [x, y] of [['from', 'fromMark'], ['to', 'toMark'], ['last', 'from'], ['last', 'fromMark']]) if (range[x] !== undefined && range[y] !== undefined) { console.error(`--${x} and --${y.replace('Mark', '-mark')}: one of the two`); process.exit(2); }
  if (['from', 'to', 'last'].some((k) => range[k] !== undefined && !Number.isFinite(range[k]))) usage();
  if (!folders.length || ['from', 'to', 'last'].some((k) => k in range && !(range[k] >= 0))) usage();
  try { const runs = runsOf(folders, tags); if (!runs.length) throw new Error('no run there has those tags'); for (const folder of runs) for (const line of said(folder, range)) console.log(line); } catch (e) { console.error(plain(e.message)); process.exit(1); }
}
