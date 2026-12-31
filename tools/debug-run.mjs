// SPDX-License-Identifier: GPL-2.0-or-later
// node tools/debug-run.mjs [--from <s>] [--to <s>] [--last <s>] [--from-mark <name>] [--to-mark <name>] <folder>...: what debug runs
// (SW_DEBUG_RUN, docs/debug-runs.md) say of their frames, a run beside the other. --from and --to: seconds since the run began;
// --last: the last seconds of it, as for a benchmark that ends the app; --from-mark and --to-mark: the first moment of that name the
// launcher kept (tools/debug.mjs run --mark), and the first of the other after it. A folder is one SW_DEBUG_RUN or the launcher
// wrote, one a collector keeps (tools/debug.mjs collect), or one `pnpm debug:runs pull` fetched (<run>/<label>)
import fs from 'node:fs'; import path from 'node:path'; import zlib from 'node:zlib'; import { fileURLToPath } from 'node:url';

export function readRun(folder) {
  const json = (name) => { const f = path.join(folder, 'files', name); return fs.existsSync(f) ? JSON.parse(fs.readFileSync(f, 'utf8')) : null; }, d = path.join(folder, 'samples');
  const start = json('start.json'); if (start?.format !== 'pisco-debug-run') throw new Error(`${folder}: no debug run (files/start.json)`); if (start.version !== 1) throw new Error(`${folder}: a run of version ${start.version}: this reads version 1`);
  const samples = fs.existsSync(d) ? fs.readdirSync(d).filter((n) => /^\d{6}\.json\.gz$/.test(n)).sort().map((n) => JSON.parse(zlib.gunzipSync(fs.readFileSync(path.join(d, n))))) : [];
  return { folder, start, gpu: json('gpu.json'), machine: json('machine.json'), end: json('end.json'), samples };
}
// each frame as { at, ms }: when it was there (ms since the run began), and how long after the one before. of: 'frames' the app gave, or 'shown' in the window
export const framesOf = (run, of = 'frames') => run.samples.flatMap((s) => { let at = s[of]?.from ?? 0; return (s[of]?.each ?? []).map((t) => ({ at: at += t / 100, ms: t / 100 })); });
export function figures(frames) {
  const ms = frames.map((f) => f.ms).sort((a, b) => a - b), n = ms.length; if (!n) return null;
  const all = ms.reduce((a, b) => a + b, 0), slow = ms.slice(-Math.max(1, Math.round(n / 100))), part = (p) => ms[Math.min(n - 1, Math.floor(n * p))];
  return { frames: n, seconds: all / 1000, fps: 1000 * n / all, low: 1000 * slow.length / slow.reduce((a, b) => a + b, 0), p50: part(0.5), p95: part(0.95), p99: part(0.99), longest: ms[n - 1] };
}
export function within(frames, { from = 0, to = Infinity, last = null }) {
  if (last !== null) from = (frames.at(-1)?.at ?? 0) / 1000 - last;
  return frames.filter((f) => f.at - f.ms >= 1000 * from && f.at <= 1000 * to);
}

// The part of a run the marks name, as { from, to } in seconds; a mark the run has not is an error
export function between(run, { fromMark = null, toMark = null }) {
  const marks = run.end?.marks ?? [], first = (name, after = -Infinity) => { const m = marks.find((x) => x.name === name && x.at >= after); if (!m) throw new Error(`${run.folder}: no mark "${name}"${after > -Infinity ? ' after the first' : ''} (its marks: ${[...new Set(marks.map((x) => x.name))].join(', ') || 'none'})`); return m.at; };
  const from = fromMark === null ? null : first(fromMark), to = toMark === null ? null : first(toMark, from ?? -Infinity);
  return { ...(from === null ? {} : { from: from / 1000 }), ...(to === null ? {} : { to: to / 1000 }) };
}
// What a run says, in lines
export function said(folder, range = {}) {
  const run = readRun(folder), { start, gpu, end, machine } = run, last = run.samples.at(-1), n = (x, d = 1) => x.toFixed(d), part = { ...range, ...between(run, range) };
  const drawn = gpu ? `${gpu.name} (${gpu.backend}, ray queries: ${gpu.rays ? 'yes' : 'no'})` : start.outside ? 'a program of the computer\'s own' : 'it never opened its GPU', power = machine?.power ? `  on ${machine.power.source === 'ac' ? 'power' : 'its battery'}` : '';
  const lines = [`${start.app.name} ${start.app.version ?? ''}  ${Object.entries(start.tags).map(([k, v]) => `${k}=${v}`).join(' ')}  ${drawn}  ${start.computer.system}${power}  ${start.began}${end || start.outside || last?.last ? '' : '  (cut short)'}`];
  for (const of of ['frames', 'shown']) { const f = figures(within(framesOf(run, of), part)); if (f) lines.push(`  ${of.padEnd(6)} ${f.frames} in ${n(f.seconds)} s: ${n(f.fps)} a second, the slowest 1 % ${n(f.low)}; ms: half within ${n(f.p50, 2)}, 95 % ${n(f.p95, 2)}, 99 % ${n(f.p99, 2)}, the longest ${n(f.longest)}`); }
  if (last) { const t = last.total, r = t.rays; lines.push(`  whole run: ${t.errors.count} errors, ${t.pipelines.made} pipelines (${t.pipelines.waits} waits, the longest ${t.pipelines.longest} ms)${r ? `, rays: ${r.built} structures built, ${r.updated} updated, ${r.tops} of instances` : ''}, ${n(last.memory.process / 2 ** 30)} GiB`); }
  if (end) lines.push(`  ended ${end.signal ? `by ${end.signal}` : `with ${end.code}`} after ${n(end.seconds)} s${end.marks.length ? `; marks: ${end.marks.map((m) => `${m.name} ${n(m.at / 1000)} s`).join(', ')}` : ''}${end.power && machine?.power && end.power.source !== machine.power.source ? `; at its end on ${end.power.source === 'ac' ? 'power' : 'its battery'}` : ''}`);
  return lines;
}

if (process.argv[1] === fileURLToPath(import.meta.url)) {
  const range = {}, folders = [], a = process.argv.slice(2), usage = () => { console.error('node tools/debug-run.mjs [--from <s>] [--to <s>] [--last <s>] [--from-mark <name>] [--to-mark <name>] <folder>...'); process.exit(2); };
  while (a.length) { const x = a.shift(), m = /^--(from|to|last)$/.exec(x), k = /^--(from|to)-mark$/.exec(x); if (m) range[m[1]] = +a.shift(); else if (k) range[`${k[1]}Mark`] = a.shift() ?? usage(); else folders.push(x); }
  if (!folders.length || ['from', 'to', 'last'].some((k) => k in range && !(range[k] >= 0))) usage();
  try { for (const folder of folders) for (const line of said(folder, range)) console.log(line); } catch (e) { console.error(e.message); process.exit(1); }
}
