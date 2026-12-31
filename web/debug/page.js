// SPDX-License-Identifier: GPL-2.0-or-later
// A debug run of a game in a page (docs/debug-runs.md, "A game in a page"): the recorder the native host has (record.js), with
// what a page knows, sent file by file to the page's own server, which keeps the run as a collector does (tools/serve.mjs --runs,
// tools/run-chrome.mjs). For development: a page loads this only when its address asks for a run, and it sends to the address the
// page came from and to no other. A server that keeps no runs refuses the first file, which ends the recording.
//   &SW_DEBUG_RUN=1 (or the run's name)   &SW_DEBUG_TAGS=<name>=<value>,...   &mark=<name>=<pattern> (more than once)
//   &power=ac or battery (where the browser does not say it; only Chrome's kind does)
// Beside the recorder's files it sends what the launcher writes for an app on the native host: files/machine.json (the power),
// files/log-<number>.txt.gz (what the app and the page printed, every 30 s: a page cannot write one log at its end) and
// files/end.json. What goes wrong here is said once and ends the recording, never the app.
import { FIRST, LAST, RUN, runName } from './names.js'; import { put } from './put.js'; import { LONG, maskAll, maskFor, maskIn, recorder, tagsOf } from './record.js';
export { LONG };

const LOG = 30_000, LINES = 20_000, QUEUE = 256;   // (ms between two parts of the log; the lines of one; the files that may wait for the place)
// (what of the page's address is a setting of the run)
const SETTINGS = ['SW_GPU_BACKEND', 'SW_GPU_HITCHES', 'SW_CLOCK', 'SW_PACE', 'SW_ENVIRON', 'scale', 'aniso', 'present', 'pipelines', 'warmup', 'foresight', 'pieces', 'storage', 'without', 'pace', 'hitches'];
const pack = async (text) => new Uint8Array(await new Response(new Blob([text]).stream().pipeThrough(new CompressionStream('gzip'))).arrayBuffer());
// (a page knows no name of its computer: of a path, the folder below Users or home is masked)
const masked = maskFor(), maskedIn = maskIn(maskAll(masked));

// The computer, as a page can say it: the browser's own words, no name of the computer and nobody's
const computer = (nav, screen) => ({ system: nav.userAgentData?.platform || nav.platform || null, agent: nav.userAgent ?? null, threads: nav.hardwareConcurrency ?? null, memory: nav.deviceMemory ? nav.deviceMemory * 2 ** 30 : null, ...(screen ? { screen: [screen.width, screen.height], ratio: globalThis.devicePixelRatio ?? null } : {}) });
// { source: 'ac' | 'battery', percent } or null: what the address says, else the browser, where it does
async function power(q, nav) {
  const said = q.get('power'); if (said === 'ac' || said === 'battery') return { source: said, percent: null };
  try { const b = await nav.getBattery?.(); return b ? { source: b.charging ? 'ac' : 'battery', percent: Math.round(b.level * 100) } : null; } catch { return null; }
}

// `q`: the page's query; `origin`: where the page came from, which takes the run; `about`: what is started ({ app, args }).
// `patience`: the ms the app's end waits for the place to take what is left. Throws for tags and marks that are none.
// (`send`, `now`, `nav`, `sleep`, `every`, `most`: others in the test)
export function openPageRun({ q, origin, about, say, patience = 10_000, send = put, now = () => performance.now(), nav = globalThis.navigator ?? {}, screen = globalThis.screen ?? null, sleep = (ms) => new Promise((go) => setTimeout(go, ms)), every, most }) {
  const asked = q.get('SW_DEBUG_RUN') ?? '', run = RUN.test(asked) ? asked : runName(), tags = tagsOf(q.get('SW_DEBUG_TAGS') ?? ''), place = { url: origin, key: null };
  const marks = q.getAll('mark').map((spec) => {
    const m = /^([a-z][a-z0-9-]{0,31})=(.+)$/.exec(spec); if (!m) throw new Error(`mark=${spec}: <name>=<pattern>`);
    try { return { name: m[1], pattern: new RegExp(m[2]) }; } catch (e) { throw new Error(`mark=${spec}: ${e.message}`); }
  });

  // the files go to the place in the order they were made, one at a time; what it puts off is asked again
  const queue = []; let sending = Promise.resolve(), failed = false, wait = 1000, over = false;
  const fail = (why) => { if (failed) return; failed = true; rec.stop(); clearInterval(logTimer); queue.length = 0; say(`debug run: ${why}: nothing more is recorded`); };
  const pump = async () => {
    while (queue.length && !failed) {
      const f = queue[0]; f.bytes ??= f.name.endsWith('.gz') ? await pack(f.text) : new TextEncoder().encode(f.text);
      const r = await send(place, { run, kind: f.kind, name: f.name }, f.bytes);
      // (a first file that was there: another run has this name, and the two are not made one)
      if (r.kept && r.there && f.name === FIRST) fail(`${origin} has a run named ${run} already`);
      else if (r.kept) { queue.shift(); wait = 1000; } else if (r.refused) fail(`${origin} refused ${f.kind}/${f.name} (${r.refused}: is it tools/serve.mjs --runs?)`);
      // (asked again after what the place said, a minute at most; a place that said nothing, after twice as long each time)
      else { const pause = r.wait ? r.wait * 1000 : wait; if (!r.wait) wait = Math.min(wait * 2, 60_000); await sleep(Math.min(pause, 60_000)); }
    }
  };
  const keep = (kind, name, text) => { if (failed) return; if (queue.length >= QUEUE) return fail(`${origin} does not take the files`); queue.push({ kind, name, text }); sending = sending.then(pump).catch((e) => fail(e.message)); };
  const rec = recorder({ keep, now, ...(every ? { every } : {}), ...(most ? { most } : {}), host: () => ({ memory: { heap: globalThis.performance?.memory?.usedJSHeapSize ?? null } }) });

  // what the app and the page printed: [ms since the run began, 1 (the app's) or 2 (the page's own), the line]
  const lines = [], rest = { 1: '', 2: '' }, tail = [], moments = []; let heardAll = 0, left = 0, parts = 0;
  const heard = (fd, text) => {
    const t = Math.round(rec.since(now())); heardAll++;
    for (const m of marks) if (m.pattern.test(text) && moments.length < 4096) moments.push({ name: m.name, at: t });
    const line = masked(text.length > 65_536 ? text.slice(0, 65_536) : text); tail.push(line); if (tail.length > 20) tail.shift();
    if (lines.length < LINES) lines.push(`${t}\t${fd}\t${line}`); else left++;
  };
  const flush = () => { if (lines.length) keep('files', `log-${String(++parts).padStart(6, '0')}.txt.gz`, `${lines.splice(0).join('\n')}\n`); };
  const logTimer = setInterval(flush, LOG); logTimer.unref?.();
  const ending = (how) => ({ ended: new Date().toISOString(), code: null, signal: null, ...how, seconds: Math.round(rec.since(now()) / 100) / 10, marks: moments, log: { lines: heardAll, left_out: left }, added: [] });

  rec.json(FIRST, maskedIn({ format: 'pisco-debug-run', version: 1, began: new Date().toISOString(), tags, ...about, page: true, settings: Object.fromEntries(SETTINGS.filter((k) => q.has(k)).map((k) => [k, q.get(k)])), computer: computer(nav, screen) }, ['args', 'settings']));
  const powered = power(q, nav); powered.then((p) => rec.json('machine.json', { power: p }));
  say(`debug run ${run}: its files go to ${origin}`);
  return {
    run, long: rec.long,
    // the app opened its GPU: `gpu` is what draws it, as the page knows it
    drawn: (by) => rec.drawn(by),
    frame: () => rec.frame(),
    // text the app (1) or the page (2) printed, as it came: whole lines are kept
    printed(fd, text) { if (over) return; const all = (rest[fd] + text).split('\n'); rest[fd] = all.pop(); for (const l of all) heard(fd, l.replace(/\r$/, '')); if (rest[fd].length > 65_536) { heard(fd, rest[fd]); rest[fd] = ''; } },
    // the app ended: the last sample, the rest of the log, the run's end; and all of it sent
    async end({ code = null, failed: why = null } = {}) {
      if (over) return; over = true; clearInterval(logTimer); for (const fd of [1, 2]) if (rest[fd]) heard(fd, rest[fd]);
      rec.end(); flush(); rec.json(LAST, { ...ending({ code, ...(why ? { failed: masked(String(why)) } : {}) }), power: await powered, ...(code !== 0 ? { last: tail.map((l) => (l.length > 2000 ? `${l.slice(0, 2000)} (${l.length - 2000} more)` : l)) } : {}) });
      // (a place that does not answer does not hold the app's end for long: what is left is said)
      let waited = null; const all = await Promise.race([sending.then(() => true), new Promise((go) => { waited = setTimeout(go, patience, false); })]); clearTimeout(waited);
      if (!failed) say(all && !queue.length ? `debug run ${run}: all of it is sent` : `debug run ${run}: not all of it is sent (${queue.length} files are left)`);
    },
    // the page is being left while the app runs: the run's end goes at once, in a request that outlives the page; the last
    // sample and the rest of the log follow if the browser lets them
    leave() {
      if (over || failed) return; over = true; clearInterval(logTimer);
      send(place, { run, kind: 'files', name: LAST }, new TextEncoder().encode(JSON.stringify(ending({ left: true }), null, 1)), { keepalive: true }).catch(() => {});
      rec.end(); flush();
    },
    // (for the test: all that was made is sent)
    settled: () => sending,
  };
}
