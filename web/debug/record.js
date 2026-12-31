// SPDX-License-Identifier: GPL-2.0-or-later
// The recorder of a debug run (docs/debug-runs.md): each frame's time and the back end's counters, as samples. For Node and the
// page: it knows no disk and no network. Its host keeps the files it makes (the native host writes them, web/gpu/debug-run.mjs;
// a page sends them, web/debug/page.js) and says what only a host knows. The files are named as every place names them:
//   files/start.json          what was started, on which computer, with which tags; when the run begins
//   files/gpu.json            what draws it; when the app opens its GPU
//   samples/<number>.json.gz  every ten seconds, and at the end: the time of each frame, and the back end's counters
export const EVERY = 10_000, MOST = 65_536;   // (ms a sample; frames a sample, which then ends early)
export const LONG = 50;   // (ms: a frame at least so long is kept with what it waited for, stops.js, unless SW_GPU_HITCHES says otherwise)
const hundredths = (ms) => Math.round(ms * 100);
export const tenths = (ms) => Math.round(ms * 10) / 10;

// SW_DEBUG_TAGS: `<name>=<value>`, separated by commas; what tells this run from another (`benchmark=forest,rays=1`)
export function tagsOf(text = '') {
  return Object.fromEntries((text ? text.split(',') : []).map((one) => {
    const m = /^\s*([a-z][a-z0-9-]{0,31})=([\x20-\x7e]{1,64}?)\s*$/.exec(one); if (!m) throw new Error(`SW_DEBUG_TAGS: "${one}" is not <name>=<value>`);
    return [m[1], m[2]];
  }));
}

// Text without who the person is, where that can be told: the names of the computer a host gives (its user, the user's home
// folder, the computer itself; a page knows none) wherever they are written as a word, and of anybody else the folder below Users or home on any system, as
// far as its name's first space. A name that is also a word ("max", "ray") is masked where it is the word too
const HOMES = /([\\/](?:Users|home|Documents and Settings)[\\/]+)[^\\/\s"';:,\x1e]+/gi;
const ANYONE = new Set(['root', 'admin', 'administrator', 'user', 'users', 'guest', 'home', 'runner', 'ubuntu', 'build', 'test', 'node', 'docker', 'vagrant', 'localhost']);   // (accounts that name nobody)
export function maskFor({ home = '', user = '', host = '' } = {}) {
  const names = [...new Set([home.split(/[\\/]/).filter(Boolean).at(-1) ?? '', user, host, host.split('.')[0]])].filter((n) => n.length >= 3 && !ANYONE.has(n.toLowerCase())).sort((a, b) => b.length - a.length);
  // (a whole word, in any case; after an escaped slash too: %2Fname)
  const own = names.length ? new RegExp(`(?:(?<=%[0-9A-Fa-f]{2})|(?<![A-Za-z0-9]))(?:${names.map((n) => n.replace(/[.*+?^${}()|[\]\\]/g, '\\$&')).join('|')})(?![A-Za-z0-9])`, 'gi') : null;
  return (text) => (own ? text.replace(own, '~') : text).replace(HOMES, '$1~');
}
// With a mask: every text in x masked, its values and never its keys; and `what` with those of its fields masked: the ones that
// hold what the computer or the app wrote (an argument, a path, a line). The rest are the run's own words (its format, its tags,
// the name of a mark), which a person's name must leave as they are: somebody called "pisco" or "forest" has a run that reads as
// any other
export const maskAll = (masked) => { const all = (x) => (typeof x === 'string' ? masked(x) : Array.isArray(x) ? x.map(all) : x && typeof x === 'object' ? Object.fromEntries(Object.entries(x).map(([k, v]) => [k, all(v)])) : x); return all; };
export const maskIn = (all) => (what, fields) => ({ ...what, ...Object.fromEntries(fields.filter((k) => what[k] !== undefined).map((k) => [k, all(what[k])])) });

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
// How busy the GPU and the host's threads were, as a sample keeps it: ms since the app opened its GPU, to the hundredth
const hundredth = (ms) => Math.round(ms * 100) / 100;
const loadSince = (is, was) => ({ thread: Object.fromEntries(Object.entries(is.thread).map(([k, v]) => [k, hundredth(v - (was.thread[k] ?? 0))])), gpu: is.gpu ? { busy: hundredth(is.gpu.busy - (was.gpu?.busy ?? 0)), submissions: is.gpu.submissions - (was.gpu?.submissions ?? 0) } : null });
// (the pipelines the GPU spent most of its time on, the longest first: [name, times, ms]; `named`: the names by their numbers.
// A meter that has no time inside a pass counts all of it as "between passes": that is no answer, and is not kept. A number
// is given again when the app lets a pipeline go, and its time is then under the later one's name)
const BY = 40, byPipeline = (is, was, named) => { const before = new Map((was.gpu?.by ?? []).map(([k, n, t]) => [k, [n, t]])); return is.gpu.by.map(([k, n, t]) => [k ? named.get(k) ?? `pipeline ${k}` : 'between passes', n - (before.get(k)?.[0] ?? 0), hundredth(t - (before.get(k)?.[1] ?? 0))]).filter((x) => x[2] > 0).sort((x, y) => y[2] - x[2]).slice(0, BY); };
const tidy = (waits = {}) => Object.fromEntries(Object.entries(waits).filter(([, t]) => t >= 0.05).map(([k, t]) => [k, tenths(t)]));

// `keep(kind, name, text)`: a file of the run is made; its host keeps it (a sample's text is packed by the host: its name ends
// in .gz). `host()`: what only the host knows at a sample, put into it as it is ({ page, cpu }: ms its thread was busy and the
// processor time of the process), with `memory`, the bytes it holds ({ process }, or a page's { heap }: what its scripts hold,
// where the browser says it), or nothing. What a file says is its host's to mask (maskIn): the recorder writes it as it is.
// The clock is the host's: now(), in ms
export function recorder({ keep, host = () => ({}), now = () => performance.now(), every = EVERY, most = MOST }) {
  const began = now(), since = (t) => t - began, frames = new Moments(most); let n = 0, stopped = false, ended = false;
  let backend = null, memory = null, window = null, timer = null, told = 0, sampled = 0, shown = null, shownFrom = 0, load = null, loadFrom = null, named = null;
  const json = (name, what) => { if (!stopped) keep('files', name, JSON.stringify(what, null, 1)); };
  const sample = (last = false) => {
    if (stopped || ended || !backend) return;
    const to = now(), { memory: held = {}, ...busy } = host() ?? {}; let loaded = null;
    if (load) { try { loaded = load(); } catch { load = null; } }   // (a meter that breaks is left, with what it said before: never the app's sample, nor the app)
    if (shown) for (const t of window.times()) shown.add(since(shownFrom + t));
    const long = (backend.stops?.() ?? []).filter((f) => f.n >= told).map((f) => ({ frame: f.n, at: tenths(since(f.to)), ms: tenths(f.ms), waits: tidy(f.waits), own: tidy(f.own), counts: f.counts, meanwhile: tidy(f.meanwhile) }));
    if (long.length) told = long.at(-1).frame + 1;
    const s = {
      n: ++n, from: tenths(sampled), to: tenths(since(to)), frames: frames.take(), ...(shown ? { shown: shown.take() } : {}),
      ...busy, memory: { process: null, ...held, app: memory.buffer.byteLength },
      long, total: { ...totals(backend), ...(window ? { shown: window.shown, sound: window.sound() } : {}), ...(loaded ? { load: { ...loadSince(loaded, loadFrom), ...(last && named && loaded.gpu?.by?.some(([k]) => k) ? { by: byPipeline(loaded, loadFrom, named) } : {}) } } : {}) }, ...(last ? { last: true } : {}),
    };
    sampled = since(to); keep('samples', `${String(n).padStart(6, '0')}.json.gz`, JSON.stringify(s));
  };
  return {
    long: LONG, since, json,
    // the app opened its GPU: samples begin. `window`: { times(), shown, sound() }, or null. `load()`: how busy the GPU and the
    // host's threads were so far, in ms ({ thread: { <what>: ms }, gpu: { busy, submissions, by } or null }), where the host
    // measures it; `named`: its pipelines' names by their numbers, where it measures by pipeline
    // The first sample is of the time since this moment, as its `from` says: what the host knows of itself (host()) and the
    // meter are read here once, so that the app's loading before it is in no sample. An app opens its GPU once: a second
    // call is left (it would begin the meter and the timer again)
    drawn(by) {
      if (backend) return;
      ({ backend, memory, window = null, load = null, named = null } = by); const at = since(now()); json('gpu.json', { at: tenths(at), ...by.gpu });
      sampled = at; try { host(); } catch { /* (its figures are its own to give) */ }
      if (load) { try { loadFrom = load(); } catch { load = null; } }
      if (window) { shown = new Moments(most); shownFrom = now(); window.times(); }
      timer = setInterval(sample, every); timer.unref?.();
    },
    // the app gave a frame
    frame() { if (frames.add(since(now()))) sample(); },
    sample,
    // the app ended: the last sample, and none after it (a page may go on drawing)
    end() { clearInterval(timer); sample(true); ended = true; },
    // nothing more is recorded (its host could not keep a file)
    stop() { stopped = true; clearInterval(timer); },
  };
}
