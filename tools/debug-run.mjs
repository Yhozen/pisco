// SPDX-License-Identifier: GPL-2.0-or-later
// node tools/debug-run.mjs [--from <s>] [--to <s>] [--last <s>] <folder>...: what debug runs (SW_DEBUG_RUN, docs/debug-runs.md) say of
// their frames, a run beside the other. --from and --to: seconds since the run began; --last: the last seconds of it, as for a
// benchmark that ends the app. A folder is one SW_DEBUG_RUN wrote, or one `pnpm debug:runs pull` fetched (<run>/<label>)
import fs from 'node:fs'; import path from 'node:path'; import zlib from 'node:zlib'; import { fileURLToPath } from 'node:url';

export function readRun(folder) {
  const json = (name) => { const f = path.join(folder, 'files', name); return fs.existsSync(f) ? JSON.parse(fs.readFileSync(f, 'utf8')) : null; }, d = path.join(folder, 'samples');
  const start = json('start.json'); if (start?.format !== 'pisco-debug-run') throw new Error(`${folder}: no debug run (files/start.json)`); if (start.version !== 1) throw new Error(`${folder}: a run of version ${start.version}: this reads version 1`);
  const samples = fs.existsSync(d) ? fs.readdirSync(d).filter((n) => /^\d{6}\.json\.gz$/.test(n)).sort().map((n) => JSON.parse(zlib.gunzipSync(fs.readFileSync(path.join(d, n))))) : [];
  return { folder, start, gpu: json('gpu.json'), samples };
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

if (process.argv[1] === fileURLToPath(import.meta.url)) {
  const range = {}, folders = []; const a = process.argv.slice(2);
  while (a.length) { const x = a.shift(), m = /^--(from|to|last)$/.exec(x); if (m) range[m[1]] = +a.shift(); else folders.push(x); }
  if (!folders.length || Object.values(range).some((v) => !(v >= 0))) { console.error('node tools/debug-run.mjs [--from <s>] [--to <s>] [--last <s>] <folder>...'); process.exit(2); }
  for (const folder of folders) {
    const run = readRun(folder), { start, gpu } = run, end = run.samples.at(-1), n = (x, d = 1) => x.toFixed(d);
    console.log(`${start.app.name} ${start.app.version ?? ''}  ${Object.entries(start.tags).map(([k, v]) => `${k}=${v}`).join(' ')}  ${gpu ? `${gpu.name} (${gpu.backend}, ray queries: ${gpu.rays ? 'yes' : 'no'})` : 'it never opened its GPU'}  ${start.computer.system}  ${start.began}${end?.last ? '' : '  (cut short)'}`);
    for (const of of ['frames', 'shown']) { const f = figures(within(framesOf(run, of), range)); if (f) console.log(`  ${of.padEnd(6)} ${f.frames} in ${n(f.seconds)} s: ${n(f.fps)} a second, the slowest 1 % ${n(f.low)}; ms: half within ${n(f.p50, 2)}, 95 % ${n(f.p95, 2)}, 99 % ${n(f.p99, 2)}, the longest ${n(f.longest)}`); }
    if (end) { const t = end.total, r = t.rays; console.log(`  whole run: ${t.errors.count} errors, ${t.pipelines.made} pipelines (${t.pipelines.waits} waits, the longest ${t.pipelines.longest} ms)${r ? `, rays: ${r.built} structures built, ${r.updated} updated, ${r.tops} of instances` : ''}, ${n(end.memory.process / 2 ** 30)} GiB`); }
  }
}
