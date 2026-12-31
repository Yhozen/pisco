// SPDX-License-Identifier: GPL-2.0-or-later
// A debug run of a game in a page (docs/debug-runs.md, "A game in a page"): the recorder the native host has (record.js), with
// what a page knows, sent file by file to the page's own server, which keeps the run as a collector does (tools/serve.mjs --runs,
// tools/run-chrome.mjs). For development: a page loads this only when its address asks for a run, and it sends to the address the
// page came from and to no other. A server that keeps no runs refuses the first file, which ends the recording.
//   &SW_DEBUG_RUN=1 (or the run's name)   &SW_DEBUG_TAGS=<name>=<value>,...   &mark=<name>=<pattern> (more than once)
//   &power=ac or battery (where the browser does not say it; only Chrome's kind does)
// A mark's pattern is read as the address has it, with %xx as its characters: a "+" is a "+", not a space (\d+ is common).
// Beside the recorder's files it sends what the launcher writes for an app on the native host: files/machine.json (the power),
// files/log-<number>.txt.gz (what the app and the page printed, every 30 s: a page cannot write one log at its end) and
// files/end.json. What goes wrong while it records is said once and ends the recording, never the app. What is wrong in the
// address (a tag, a mark, the power, the run's name) is said before the app starts, and the app does not start: as on the native
// host, a run that is not the one asked for is of no use.
// A page has no program beside it that outlives it. When it is hidden (its tab left, its phone locked) it sends what it has:
// a sample and the log so far. When it is left it sends its end at once, small enough for a request that outlives the page
// (64 KiB is what a browser lets one be); what it made since it was hidden may not come.
import { FIRST, LAST, RUN, runName } from './names.js'; import { put } from './put.js'; import { LONG, maskAll, maskFor, maskIn, recorder, tagsOf } from './record.js';
export { LONG };

// (ms between two parts of the log; the lines and the characters of one; the files that may wait for the place; the ms the
// app's end waits for the place)
export const LOG = 30_000, LINES = 20_000, PART = 4 << 20, QUEUE = 256, PATIENCE = 10_000;
const MARKS = 4096, LEFT = 512, SOON = 1000;   // (the moments kept, as the launcher keeps them; those a left page's end has room for; ms the end waits for the power)
// (what of the page's address is a setting of the run: what the page or the runtime in it reads, not the native host's own)
const SETTINGS = ['SW_CLOCK', 'SW_PACE', 'SW_ENVIRON', 'scale', 'aniso', 'present', 'pipelines', 'warmup', 'foresight', 'pieces', 'storage', 'without', 'pace', 'hitches'];
const pack = async (text) => new Uint8Array(await new Response(new Blob([text]).stream().pipeThrough(new CompressionStream('gzip'))).arrayBuffer());
// (a page knows no name of its computer: of a path, the folder below Users or home is masked)
const masked = maskFor(), maskedIn = maskIn(maskAll(masked));

// The computer, as a page can say it: the browser's own words, no name of the computer and nobody's
const computer = (nav, screen) => ({ system: nav.userAgentData?.platform || nav.platform || null, agent: nav.userAgent ?? null, threads: nav.hardwareConcurrency ?? null, memory: nav.deviceMemory ? nav.deviceMemory * 2 ** 30 : null, ...(screen ? { screen: [screen.width, screen.height], ratio: globalThis.devicePixelRatio ?? null } : {}) });
// { source: 'ac' | 'battery', percent } or null: what the address says (it wins: whoever wrote it knows), else the browser,
// where it does
async function power(q, nav) {
  const said = q.get('power'); if (said) return { source: said, percent: null };
  try { const b = await nav.getBattery?.(); return b ? { source: b.charging ? 'ac' : 'battery', percent: Math.round(b.level * 100) } : null; } catch { return null; }
}

// `q`: the page's query; `search`: the same as the address has it ("?a=b&..."), for the marks' patterns; `origin`: where the
// page came from, which takes the run; `about`: what is started ({ app, args }).
// `patience`: the ms the app's end waits for the place to take what is left. Throws for what the address has wrong.
// (`send`, `now`, `nav`, `sleep`, `every`, `most`, `parts`: others in the test)
export function openPageRun({ q, search = null, origin, about, say, patience = PATIENCE, parts: logEvery = LOG, send = put, now = () => performance.now(), nav = globalThis.navigator ?? {}, screen = globalThis.screen ?? null, sleep = (ms) => new Promise((go) => setTimeout(go, ms)), every, most }) {
  const asked = q.get('SW_DEBUG_RUN') ?? '', given = q.get('power');
  if (asked !== '1' && !RUN.test(asked)) throw new Error(`SW_DEBUG_RUN=${asked}: 1, or a run's own name (as ${runName()})`);
  if (given !== null && given !== 'ac' && given !== 'battery') throw new Error(`power=${given}: ac or battery`);
  const run = asked === '1' ? runName() : asked, tags = tagsOf(q.get('SW_DEBUG_TAGS') ?? ''), place = { url: origin, key: null };
  // (URLSearchParams reads a "+" as a space, which no pattern means)
  const specs = search === null ? q.getAll('mark') : search.replace(/^\?/, '').split('&').filter((p) => p.startsWith('mark=')).map((p) => { try { return decodeURIComponent(p.slice(5)); } catch { return p.slice(5); } });
  const marks = specs.map((spec) => {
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
      // (a first file that was there at the first asking: another run has this name, and the two are not made one. Asked a
      // second time it may be this page's own, whose first answer was lost)
      if (r.kept && r.there && f.name === FIRST && !f.asked) fail(`${origin} has a run named ${run} already`);
      else if (r.kept) { queue.shift(); wait = 1000; }
      // (the first file refused: the place takes no runs. A later one that is too large is left out, and the rest goes on)
      else if (r.refused && f.name !== FIRST && String(r.refused) === '413') { queue.shift(); say(`debug run: ${origin} takes no file as large as ${f.kind}/${f.name} (${f.bytes.length} bytes): it is left out`); }
      // (421: tools/serve.mjs takes runs when it is asked as this computer or by a tailnet's name, as a collector does)
      else if (r.refused) fail(`${origin} refused ${f.kind}/${f.name} (${r.refused}${String(r.refused) === '421' ? ': its server takes runs as 127.0.0.1, localhost or a tailnet\'s name only' : f.name === FIRST ? ': is it tools/serve.mjs --runs?' : ''})`);
      // (asked again after what the place said, a minute at most; a place that said nothing, after twice as long each time)
      else { f.asked = true; const pause = r.wait ? r.wait * 1000 : wait; if (!r.wait) wait = Math.min(wait * 2, 60_000); await sleep(Math.min(pause, 60_000)); }
    }
  };
  const keep = (kind, name, text) => { if (failed) return; if (queue.length >= QUEUE) return fail(`${origin} does not take the files`); queue.push({ kind, name, text }); sending = sending.then(pump).catch((e) => fail(e.message)); };
  const rec = recorder({ keep, now, ...(every ? { every } : {}), ...(most ? { most } : {}), host: () => ({ memory: { heap: globalThis.performance?.memory?.usedJSHeapSize ?? null } }) });

  // what the app and the page printed: [ms since the run began, 1 (the app's) or 2 (the page's own), the line]
  const lines = [], rest = { 1: '', 2: '' }, tail = [], moments = []; let heardAll = 0, left = 0, parts = 0, size = 0, unmarked = 0;
  const heard = (fd, text) => {
    const t = Math.round(rec.since(now())); heardAll++;
    for (const m of marks) if (m.pattern.test(text)) { if (moments.length < MARKS) moments.push({ name: m.name, at: t }); else unmarked++; }
    const line = masked(text.length > 65_536 ? text.slice(0, 65_536) : text); tail.push(line); if (tail.length > 20) tail.shift();
    // (a part has its lines and its size: one the place would refuse for its size is of no use)
    if (lines.length < LINES && size + line.length <= PART) { lines.push(`${t}\t${fd}\t${line}`); size += line.length; } else left++;
  };
  const flush = () => { if (lines.length) { size = 0; keep('files', `log-${String(++parts).padStart(6, '0')}.txt.gz`, `${lines.splice(0).join('\n')}\n`); } };
  const logTimer = setInterval(flush, logEvery); logTimer.unref?.();
  const ending = (how) => ({ ended: new Date().toISOString(), code: null, signal: null, ...how, seconds: Math.round(rec.since(now()) / 100) / 10, marks: moments, ...(unmarked ? { marks_left_out: unmarked } : {}), log: { lines: heardAll, left_out: left }, added: [] });
  const cut = (l, most) => (l.length > most ? `${l.slice(0, most)} (${l.length - most} more)` : l);

  rec.json(FIRST, maskedIn({ format: 'pisco-debug-run', version: 1, began: new Date().toISOString(), tags, ...about, page: true, settings: Object.fromEntries(SETTINGS.filter((k) => q.has(k)).map((k) => [k, q.get(k)])), computer: computer(nav, screen) }, ['args', 'settings']));
  // (the power when the run began, and again at its end, for which the end waits a second and no longer)
  let lastPower = null; const powered = power(q, nav); powered.then((p) => { lastPower = p; rec.json('machine.json', { power: p }); });
  const powerNow = () => { let t; return Promise.race([power(q, nav).then((p) => { lastPower = p; return p; }), new Promise((go) => { t = setTimeout(go, SOON, lastPower); })]).finally(() => clearTimeout(t)); };
  say(`debug run ${run}: its files go to ${origin}`);
  return {
    run, long: rec.long,
    // the app opened its GPU: `gpu` is what draws it, as the page knows it
    drawn: (by) => rec.drawn(by),
    frame: () => rec.frame(),
    // text the app (1) or the page (2) printed, as it came: whole lines are kept
    printed(fd, text) { if (over) return; const all = (rest[fd] + text).split('\n'); rest[fd] = all.pop(); for (const l of all) heard(fd, l.replace(/\r$/, '')); if (rest[fd].length > 65_536) { heard(fd, rest[fd]); rest[fd] = ''; } },
    // the app ended, or who ran the page stops it while the app runs (`stopped`): the last sample, the rest of the log, the
    // run's end; and all of it sent
    async end({ code = null, failed: why = null, stopped = false } = {}) {
      if (over) return; over = true; clearInterval(logTimer); for (const fd of [1, 2]) if (rest[fd]) heard(fd, rest[fd]);
      rec.end(); flush(); const how = ending({ code, ...(stopped ? { stopped: true } : {}), ...(why ? { failed: masked(String(why)) } : {}) });
      rec.json(LAST, { ...how, power: await powerNow(), ...(code !== 0 ? { last: tail.map((l) => cut(l, 2000)) } : {}) });
      // (a place that does not answer does not hold the app's end for long: what is left is said)
      let waited = null; const all = await Promise.race([sending.then(() => true), new Promise((go) => { waited = setTimeout(go, patience, false); })]); clearTimeout(waited);
      if (!failed) say(all && !queue.length ? `debug run ${run}: all of it is sent` : `debug run ${run}: not all of it is sent (${queue.length} files are left)`);
    },
    // the page is hidden while the app runs (its tab left, its phone locked): it may never be seen again, and may be thrown
    // away without a word. What it has goes now: a sample, and the log so far
    hidden() { if (over || failed) return; rec.sample(); flush(); },
    // the page is being left while the app runs: the run's end goes at once, in a request that outlives the page, which a
    // browser lets be 64 KiB: its last marks and lines, each line short. The last sample and the rest of the log follow if
    // the browser lets them, which it seldom does
    leave() {
      if (over || failed) return; over = true; clearInterval(logTimer); for (const fd of [1, 2]) if (rest[fd]) heard(fd, rest[fd]);
      const how = ending({ left: true }), fewer = moments.length - LEFT;
      const end = { ...how, ...(fewer > 0 ? { marks: moments.slice(-LEFT), marks_left_out: unmarked + fewer } : {}), power: lastPower, last: tail.map((l) => cut(l, 200)) };
      send(place, { run, kind: 'files', name: LAST }, new TextEncoder().encode(JSON.stringify(end)), { keepalive: true }).catch(() => {});
      rec.end(); flush();
    },
    // (for the test: all that was made is sent)
    settled: () => sending,
  };
}
