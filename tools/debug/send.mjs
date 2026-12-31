// SPDX-License-Identifier: GPL-2.0-or-later
// A debug run's files to the places that take them (docs/debug-runs.md): the Worker, a developer's own computer. A place is asked
// for each file once it is whole, start.json first and end.json last, and what it answered is written down beside the run
// (<run>/sent/<12 letters of the place's address, hashed>.txt), so that a file is sent once though the sending is begun again: by the launcher while the app runs, by
// `node tools/debug.mjs send` for a run made by hand or one that could not be sent, by a collector that passes its runs on.
import fs from 'node:fs'; import path from 'node:path'; import crypto from 'node:crypto'; import os from 'node:os';
import { FIRST, KINDS, LAST, MOST, RUN, runName } from '../../web/debug/names.js'; import { put } from '../../web/debug/put.js';

const first = ['start.json', 'gpu.json'];   // (what a reader needs before the rest)
// A run's whole files as { kind, name, file, size }, in the order they are sent (one being written ends in .part)
export function filesOf(folder) {
  const of = (kind) => { let names = []; try { names = fs.readdirSync(path.join(folder, kind)); } catch {} return names.filter((n) => KINDS[kind].test(n) && !n.endsWith('.part')).sort().flatMap((name) => { const file = path.join(folder, kind, name); try { return [{ kind, name, file, size: fs.statSync(file).size }]; } catch { return []; } }); };
  const files = of('files'), rank = (f) => (f.name === LAST ? 2 : first.includes(f.name) ? 0 : 1);
  return [...files.filter((f) => rank(f) === 0).sort((a, b) => first.indexOf(a.name) - first.indexOf(b.name)), ...files.filter((f) => rank(f) === 1), ...of('samples'), ...files.filter((f) => rank(f) === 2)];
}
// The name a run is sent under: its folder's when that is one (the launcher's), else one made from when it began, and kept
export function nameOf(folder) {
  const base = path.basename(path.resolve(folder)), kept = path.join(folder, 'sent', 'name.txt'); if (RUN.test(base)) return base;
  try { const n = fs.readFileSync(kept, 'utf8').trim(); if (RUN.test(n)) return n; } catch {}
  const began = Date.parse(JSON.parse(fs.readFileSync(path.join(folder, 'files', FIRST), 'utf8')).began), name = runName(new Date(Number.isFinite(began) ? began : Date.now()));
  fs.mkdirSync(path.dirname(kept), { recursive: true }); fs.writeFileSync(kept, `${name}\n`); return name;
}

// What a place answered for each file of a run: `kept <kind>/<name>` or `refused <status> <kind>/<name>`, a line each
function ledger(folder, place) {
  const file = path.join(folder, 'sent', `${crypto.createHash('sha256').update(place.url).digest('hex').slice(0, 12)}.txt`), settled = new Set();
  try { for (const l of fs.readFileSync(file, 'utf8').split('\n')) { const key = l.split(' ').at(-1); if (key) settled.add(key); } } catch {}
  return { has: (f) => settled.has(`${f.kind}/${f.name}`), note(f, how) { settled.add(`${f.kind}/${f.name}`); fs.mkdirSync(path.dirname(file), { recursive: true }); fs.appendFileSync(file, `${how} ${f.kind}/${f.name}\n`); } };
}

// The places of a file: { "to": [{ "url": "https://...", "key": "<a file with the key>" }] }. A key is read here and goes
// nowhere but into its place's requests, and only over https (or to this computer)
export function placesOf(file) {
  const form = `${file}: a places file is { "to": [{ "url": "https://...", "key": "<a file with the key>" }] }`;
  let to; try { ({ to } = JSON.parse(fs.readFileSync(file, 'utf8'))); } catch (e) { throw new Error(e.code ? `${file}: it cannot be read (${e.code})` : form); }   // (not JSON's own words: they quote the file)
  if (!Array.isArray(to) || to.some((p) => typeof p?.url !== 'string' || !['undefined', 'string'].includes(typeof p.key))) throw new Error(form);
  return to.map(({ url, key }) => { try { return placeAt(url, key ? path.resolve(path.dirname(file), key.replace(/^~(?=$|[\\/])/, os.homedir())) : null); } catch (e) { throw new Error(`${file}: ${e.message}`); } });
}
export function placeAt(url, keyFile = null) {
  let u; try { u = new URL(url); } catch { throw new Error(`${url}: a place is an address, https://...`); }
  const here = ['127.0.0.1', 'localhost', '[::1]'].includes(u.hostname); if (u.protocol !== 'https:' && !(u.protocol === 'http:' && here)) throw new Error(`${url}: a place is https (or http on this computer)`);
  if (u.search || u.hash || u.username || u.password) throw new Error(`${u.origin}${u.pathname}: a place is an address alone: no "?", no "#", no name before an "@"`);
  // (what "key" holds is not said back: somebody may have put the key itself there)
  let key = null; if (keyFile) { try { key = fs.readFileSync(keyFile, 'utf8').trim(); } catch (e) { throw new Error(`${u.host}: the file of its key cannot be read (${e.code}): "key" names a file, never the key itself`); } if (!key) throw new Error(`${u.host}: no key in the file of its key`); }
  return { url: `${u.origin}${u.pathname}`.replace(/\/+$/, ''), name: u.host, key };
}
// The places a run was started for (the launcher writes them down), and of `places` those among them. A run goes on its own to
// no place it was not started for: one sent to a developer's computer is not sent to the Worker because a later run is.
// `null`: nobody wrote them down (a run made by hand, one a collector keeps)
const meant = (folder) => path.join(folder, 'sent', 'places.txt');
export function meantFor(folder, places) { fs.mkdirSync(path.dirname(meant(folder)), { recursive: true }); fs.writeFileSync(meant(folder), places.map((p) => `${p.url}\n`).join('')); }
export function meantOf(folder, places) { let urls; try { urls = fs.readFileSync(meant(folder), 'utf8').split('\n').filter(Boolean); } catch { return null; } return places.filter((p) => urls.includes(p.url)); }

// Sends what is whole of the run in `folder` to each place, and goes on as more of it comes until over() says the run has ended
// and all of it is settled, or the place has been waited for long enough: `patience` ms since the run's end or the last file
// it settled (a place that counts the files of a minute is waited out while files still go), and no more than `reach` ms of
// those for a place that gives no answer at all. The answer, by place: how many files it kept, refused, and has not, and
// `why` it has not (a status, or what the network said).
export async function sendRun({ folder, places, over = () => true, patience = 0, reach = patience, poll = 500, say = () => {}, send = put, sleep = (ms) => new Promise((go) => setTimeout(go, ms)), now = () => Date.now() }) {
  const run = nameOf(folder), begun = () => fs.existsSync(path.join(folder, 'files', FIRST)); let ended = over() ? now() : null;   // (a run that had ended: the waits count from now)
  const one = async (place) => {
    const book = ledger(folder, place), tally = { place: place.name, kept: 0, refused: 0, left: 0 }; let wait = 1000, moved = 0, heard = false;
    const until = (answers = true) => { if (ended === null && over()) ended = now(); return ended === null ? Infinity : Math.max(ended, moved) + (answers ? patience : Math.min(patience, reach)); };
    for (;;) {
      // (start.json goes first: while the run still runs, nothing goes before it is there. end.json goes last)
      const done = over(), todo = filesOf(folder).filter((f) => !book.has(f)), next = !done && !begun() ? undefined : todo.find((f) => f.name !== LAST || f.kind !== 'files' || (done && todo.length === 1));
      if (!next) { if (done && !todo.length) return tally; if (now() >= until()) { tally.left = todo.length; return tally; } await sleep(poll); continue; }
      if (next.size > MOST[next.kind]) { book.note(next, 'refused 413'); tally.refused++; say(`debug: ${next.kind}/${next.name} is ${next.size} bytes, more than a place takes (${MOST[next.kind]}): not sent`); continue; }
      // (a place that has given no answer yet has no longer for this file than it is waited for at all, once the run has ended)
      const r = await send(place, { run, kind: next.kind, name: next.name }, fs.readFileSync(next.file), heard || ended === null ? {} : { within: Math.max(1000, until(false) - now()) });
      if (r.kept || r.refused || /^\d+$/.test(String(r.why))) heard = true;
      if (r.kept) { book.note(next, 'kept'); tally.kept++; wait = 1000; moved = now(); continue; }
      // (not written down: with a key it knows, or asked by a name it takes, all of it goes)
      if (away(r.refused)) { say(r.refused === 401 ? `debug: ${place.name} does not know this key: nothing is sent there` : `debug: ${place.name} does not take the name it is asked by as its own (421; a collector is told its names with --host): nothing is sent there`); tally.left = todo.length; tally.why = `${r.refused}`; return tally; }
      if (r.refused) { book.note(next, `refused ${r.refused}`); tally.refused++; moved = now(); say(`debug: ${place.name} refused ${next.kind}/${next.name} (${r.refused}): not sent`); continue; }
      // (a place says how long, but is never waited for longer than a minute at a time: the run's end is seen in between)
      const pause = Math.min(1000 * (r.wait ?? wait / 1000), 60_000); wait = Math.min(wait * 2, 60_000);
      if (now() + pause > until(answered(r.why))) { tally.left = todo.length; tally.why = r.why; return tally; }
      await sleep(pause);
    }
  };
  return Promise.all(places.map(one));
}
// Whether what a place has not kept was the place's own answer (a status), or no answer of its (the network's word, a wrong key)
export const answered = (why) => /^\d+$/.test(String(why)) && !away(why);
// The answers that are of the place and not of a file: it does not know the key (401), or is not the place that was asked (421)
export const away = (why) => ['401', '421'].includes(String(why));
// The runs of a folder: each folder in it whose files/start.json is a debug run's
const isRun = (d) => { try { return JSON.parse(fs.readFileSync(path.join(d, 'files', FIRST), 'utf8')).format === 'pisco-debug-run'; } catch { return false; } };
export const runsIn = (runs) => { let names = []; try { names = fs.readdirSync(runs); } catch {} return names.map((n) => path.join(runs, n)).filter(isRun).sort(); };
