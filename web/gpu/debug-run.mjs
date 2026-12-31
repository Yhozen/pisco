// SPDX-License-Identifier: GPL-2.0-or-later
// A debug run (SW_DEBUG_RUN=<folder>, docs/debug-runs.md): how an app ran on the native host, as files. For development only:
// without the variable nothing here is loaded. It opens no connection: what is written, a launcher may send. The files lie as
// the debug Worker names them (cloud/README.md, "Debug runs"):
//   files/start.json          what was started, on which computer, with which tags; when the run begins
//   files/gpu.json            what draws it; when the app opens its GPU
//   samples/<number>.json.gz  every ten seconds, and at the end: the time of each frame, and the host's counters
// A file has its name once it is whole. What goes wrong here is said once and ends the recording, never the app.
import fs from 'node:fs'; import os from 'node:os'; import path from 'node:path'; import zlib from 'node:zlib'; import { promisify } from 'node:util';

const gzip = promisify(zlib.gzip), EVERY = 10_000, MOST = 65_536;   // (ms a sample; frames a sample, which then ends early)
const LONG = 50;   // (ms: a frame at least so long is kept with what it waited for, stops.js, unless SW_GPU_HITCHES says otherwise)
const SETTINGS = ['SW_GPU_BACKEND', 'SW_GPU_NAME', 'SW_GPU_RAYS', 'SW_GPU_HITCHES', 'SW_WINDOW', 'SW_DISPLAY', 'SW_CLOCK', 'SW_PACE', 'SW_ENVIRON'];
const hundredths = (ms) => Math.round(ms * 100), tenths = (ms) => Math.round(ms * 10) / 10;

// SW_DEBUG_TAGS: `<name>=<value>`, separated by commas; what tells this run from another (`benchmark=forest,rays=1`)
export function tagsOf(text = '') {
  return Object.fromEntries((text ? text.split(',') : []).map((one) => {
    const m = /^\s*([a-z][a-z0-9-]{0,31})=([\x20-\x7e]{1,64}?)\s*$/.exec(one); if (!m) throw new Error(`SW_DEBUG_TAGS: "${one}" is not <name>=<value>`);
    return [m[1], m[2]];
  }));
}
// Text without who the person is, where that can be told: the names of this computer (its user, the user's home folder, the
// computer itself) wherever they are written as a word, and of anybody else the folder below Users or home on any system, as
// far as its name's first space. A name that is also a word ("max", "ray") is masked where it is the word too
const HOMES = /([\\/](?:Users|home|Documents and Settings)[\\/]+)[^\\/\s"';:,\x1e]+/gi;
const ANYONE = new Set(['root', 'admin', 'administrator', 'user', 'users', 'guest', 'home', 'runner', 'ubuntu', 'build', 'test', 'node', 'docker', 'vagrant', 'localhost']);   // (accounts that name nobody)
export function maskFor({ home = '', user = '', host = '' } = {}) {
  const names = [...new Set([home.split(/[\\/]/).filter(Boolean).at(-1) ?? '', user, host, host.split('.')[0]])].filter((n) => n.length >= 3 && !ANYONE.has(n.toLowerCase())).sort((a, b) => b.length - a.length);
  // (a whole word, in any case; after an escaped slash too: %2Fname)
  const own = names.length ? new RegExp(`(?:(?<=%[0-9A-Fa-f]{2})|(?<![A-Za-z0-9]))(?:${names.map((n) => n.replace(/[.*+?^${}()|[\]\\]/g, '\\$&')).join('|')})(?![A-Za-z0-9])`, 'gi') : null;
  return (text) => (own ? text.replace(own, '~') : text).replace(HOMES, '$1~');
}
const mine = () => { try { return { home: os.homedir(), user: os.userInfo().username, host: os.hostname() }; } catch { return {}; } };
export const masked = maskFor(mine());
export const maskedAll = (x) => (typeof x === 'string' ? masked(x) : Array.isArray(x) ? x.map(maskedAll) : x && typeof x === 'object' ? Object.fromEntries(Object.entries(x).map(([k, v]) => [k, maskedAll(v)])) : x);
// `what` with those of its fields masked: the ones that hold what the computer or the app wrote (an argument, a path, a line).
// The rest are the run's own words (its format, its tags, the name of a mark), which a person's name must leave as they are:
// somebody called "pisco" or "forest" has a run that reads as any other
export const maskedIn = (what, fields) => ({ ...what, ...Object.fromEntries(fields.filter((k) => what[k] !== undefined).map((k) => [k, maskedAll(what[k])])) });

// Moments (ms), each kept as how long after the one before it. `from` is the moment the first is counted from: the last of the
// sample before. Whole hundredths of a millisecond, whose sums are right: what one was rounded by, the next makes good
class Moments {
  constructor(size = MOST) { this.at = new Float64Array(size); this.n = 0; this.last = null; }
  add(t) { this.at[this.n++] = t; return this.n === this.at.length; }
  take() {
    let last = this.last, k = 0; if (last === null && this.n) last = hundredths(this.at[k++]);
    const from = last, each = new Array(this.n - k); for (let i = 0; k < this.n; k++, i++) { const t = hundredths(this.at[k]); each[i] = t - last; last = t; }
    this.last = last; this.n = 0; return { from: from === null ? null : from / 100, each };
  }
}

const totals = (s) => ({
  presents: s.presents, draws: s.draws, dispatches: s.compute?.dispatches ?? 0, skipped: { ...s.skipped }, errors: { count: s.errors.count, kinds: { ...s.errors.kinds } },
  pipelines: { made: s.pipes?.made ?? 0, waits: s.pipes?.waits ?? 0, waited: tenths(s.pipes?.waited ?? 0), longest: tenths(s.pipes?.longest ?? 0) },
  ...(s.rays ? { rays: { built: s.rays.built, updated: s.rays.updated, triangles: Math.round(s.rays.triangles), tops: s.rays.tops, instances: s.rays.instances } } : {}),
});

// The computer, as a run says it: no name of it, and nobody's
export const computer = () => ({ system: process.platform, release: os.release(), arch: process.arch, processor: os.cpus()[0]?.model ?? null, threads: os.cpus().length, memory: os.totalmem(), load: os.loadavg()[0], node: process.version });

// `about`: what is started ({ app, args }); `env`: the runtime's variables. Throws for a folder with a run in it, and for tags that are none
export function openRun({ folder, about, env = {}, say, now = () => performance.now(), every = EVERY, most = MOST }) {
  const tags = tagsOf(env.SW_DEBUG_TAGS), at = path.resolve(folder), samples = path.join(at, 'samples'), files = path.join(at, 'files');
  if (fs.existsSync(path.join(files, 'start.json'))) throw new Error(`SW_DEBUG_RUN: ${folder} has a run in it already`);
  fs.mkdirSync(samples, { recursive: true }); fs.mkdirSync(files, { recursive: true });
  const began = now(), since = (t) => t - began; let writing = Promise.resolve(), failed = false, n = 0;
  const write = (file, make) => { writing = writing.then(async () => { if (failed) return; const part = `${file}.part`; await fs.promises.writeFile(part, await make()); await fs.promises.rename(part, file); }).catch((e) => { if (!failed) say(`debug run: ${e.message}: nothing more is recorded`); failed = true; clearInterval(timer); }); };
  const json = (name, what) => { const text = JSON.stringify(what, null, 1); write(path.join(files, name), () => text); };

  const frames = new Moments(most); let backend = null, memory = null, window = null, timer = null, told = 0, sampled = 0, busy = performance.eventLoopUtilization(), cpu = process.cpuUsage(), shown = null, shownFrom = 0;
  const sample = (last = false) => {
    if (failed || !backend) return;
    const to = now(), loop = performance.eventLoopUtilization(), used = process.cpuUsage(cpu), page = loop.active - busy.active; busy = loop; cpu = process.cpuUsage();
    if (shown) for (const t of window.times()) shown.add(since(shownFrom + t));
    const long = (backend.stops?.() ?? []).filter((f) => f.n >= told).map((f) => ({ frame: f.n, at: tenths(since(f.to)), ms: tenths(f.ms), waits: tidy(f.waits), own: tidy(f.own), counts: f.counts, meanwhile: tidy(f.meanwhile) }));
    if (long.length) told = long.at(-1).frame + 1;
    const s = {
      n: ++n, from: tenths(sampled), to: tenths(since(to)), frames: frames.take(), ...(shown ? { shown: shown.take() } : {}),
      page: tenths(page), cpu: tenths((used.user + used.system) / 1000), memory: { process: process.memoryUsage.rss(), app: memory.buffer.byteLength },
      long, total: { ...totals(backend), ...(window ? { shown: window.shown, sound: window.sound() } : {}) }, ...(last ? { last: true } : {}),
    };
    sampled = since(to); const text = JSON.stringify(s); write(path.join(samples, `${String(n).padStart(6, '0')}.json.gz`), () => gzip(text));
  };

  json('start.json', maskedIn({
    format: 'pisco-debug-run', version: 1, began: new Date().toISOString(), tags, ...about, settings: Object.fromEntries(SETTINGS.filter((k) => env[k] !== undefined).map((k) => [k, env[k]])),
    computer: computer(),
  }, ['args', 'settings']));
  return {
    long: LONG,
    // the app opened its GPU: samples begin. `window`: { times(), shown, sound() }, or null
    drawn(by) {
      ({ backend, memory, window = null } = by); json('gpu.json', { at: tenths(since(now())), ...by.gpu });
      if (window) { shown = new Moments(most); shownFrom = now(); window.times(); }
      timer = setInterval(sample, every); timer.unref?.();
    },
    // the app gave a frame
    frame() { if (frames.add(since(now()))) sample(); },
    // the app ended: the last sample, and all of them written
    async end() { clearInterval(timer); sample(true); await writing; },
  };
}
const tidy = (waits = {}) => Object.fromEntries(Object.entries(waits).filter(([, t]) => t >= 0.05).map(([k, t]) => [k, tenths(t)]));
