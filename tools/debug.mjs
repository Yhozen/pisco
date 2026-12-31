// SPDX-License-Identifier: GPL-2.0-or-later
// The debug launcher, for development (docs/debug-runs.md). PISCO Play and `pisco` never start it, and send nothing.
//   node tools/debug.mjs run [options] <image> [the app's arguments]       an app on the native host, as a debug run
//   node tools/debug.mjs run [options] <app.wasm> <exe> [arguments]        the same, without an image
//   node tools/debug.mjs run --outside [options] <program> [arguments]     a program of this computer (the real game, to compare with)
//   node tools/debug.mjs send [options] [<run's folder>...]                runs made by hand, or not sent yet (without a folder: all of --runs)
//   node tools/debug.mjs collect [--port <n>] [--runs <folder>] [options]  this computer takes runs, and passes them on to its places
// Options:
//   --to <url> [--key <file>]   a place that takes runs, and the file with its key if it asks for one; more than once
//   --places <file>             the places as a file, { "to": [{ "url", "key" }] } (default: debug.json in PISCO's home folder)
//   --runs <folder>             where runs are kept (default: debug-runs in PISCO's home folder; for collect, out/debug-collected)
//   --tag <name>=<value>        tells this run from another (SW_DEBUG_TAGS); more than once
//   --note <text>               kept with the run's end
//   --mark <name>=<pattern>     each line the app prints that the pattern finds is a moment of that name (tools/debug-run.mjs --from-mark)
//   --add <name>=<path>         after the app ended, that file (of a folder, its newest) is kept in the run as files/<name>
// The app's own settings are the environment's, as for web/run-node.mjs (SW_WINDOW=full, SW_ENVIRON, ...). Without a place the run
// is kept and nothing is sent.
import fs from 'node:fs'; import os from 'node:os'; import path from 'node:path';
import { runName } from '../web/debug/names.js'; import { said } from './debug-run.mjs';
import { collector } from './debug/collect.mjs'; import { added, launch, marked } from './debug/launch.mjs'; import { placeAt, placesOf, runsIn, sendRun } from './debug/send.mjs';

const say = (s) => process.stderr.write(`${s}\n`), stop = (line, code = 2) => { say(line); process.exit(code); };
const home = process.env.PISCO_HOME || path.join(os.homedir(), '.pisco');
const [verb, ...argv] = process.argv.slice(2), o = { to: [], tag: [], mark: [], add: [], rest: [] };
const takes = { '--to': 1, '--key': 1, '--places': 1, '--runs': 1, '--tag': 1, '--note': 1, '--mark': 1, '--add': 1, '--port': 1, '--outside': 0 };
// (options come before the app: what follows it is the app's)
while (argv.length) {
  const a = argv.shift(); if (!(a in takes)) { if (a.startsWith('--')) stop(`debug: no option ${a} (the options: the head of tools/debug.mjs)`); o.rest = [a, ...argv]; break; }
  const v = takes[a] ? argv.shift() ?? stop(`${a} needs a value`) : true, k = a.slice(2);
  if (k === 'to') o.to.push({ url: v, key: null }); else if (k === 'key') (o.to.at(-1) ?? stop('--key comes after its --to')).key = v; else if (Array.isArray(o[k])) o[k].push(v); else o[k] = v;
}
let places = [];
try {
  const file = o.places ?? path.join(home, 'debug.json');
  places = o.to.length ? o.to.map(({ url, key }) => placeAt(url, key)) : o.places || fs.existsSync(file) ? placesOf(file) : [];
} catch (e) { stop(`debug: ${e.message}`); }
const sentLine = (s) => `debug: ${s.place}: ${s.kept} files kept${s.refused ? `, ${s.refused} refused` : ''}${s.left ? `, ${s.left} not sent${s.why ? ` (${s.why})` : ''}` : ''}`;

if (verb === 'run' && o.rest.length) {
  const runs = path.resolve(o.runs ?? path.join(home, 'debug-runs')), folder = path.join(runs, runName()); let marks, add;
  try { marks = o.mark.map(marked); add = o.add.map(added); } catch (e) { stop(`debug: ${e.message}`); }
  // what earlier runs could not send goes now, behind the app's start
  const earlier = runsIn(runs); if (places.length && earlier.length) (async () => { for (const d of earlier) await sendRun({ folder: d, places }).catch(() => {}); })();
  if (!places.length) say(`debug: no place to send to (--to, or ${path.join(home, 'debug.json')}): the run is kept in ${folder}`);
  let r; try { r = await launch({ command: o.rest, folder, outside: !!o.outside, tags: o.tag.join(','), note: o.note ?? null, marks, add, places, say }); } catch (e) { stop(`debug: ${e.message}`); }
  try { for (const line of said(folder)) say(line); } catch (e) { say(`debug: ${e.message}`); }
  say(`debug: the run is in ${folder}`); process.exit(r.signal ? 1 : r.code ?? 1);
} else if (verb === 'send') {
  if (!places.length) stop(`debug: no place to send to (--to, or ${path.join(home, 'debug.json')})`);
  const folders = o.rest.length ? o.rest : runsIn(path.resolve(o.runs ?? path.join(home, 'debug-runs'))); let left = 0;
  for (const folder of folders) { try { for (const s of await sendRun({ folder, places, patience: 60_000, say })) { if (s.kept || s.refused || s.left) say(`${sentLine(s)}  ${folder}`); left += s.left; } } catch (e) { say(`debug: ${folder}: ${e.message}`); left++; } }
  process.exit(left ? 1 : 0);
} else if (verb === 'collect' && !o.rest.length) {
  const runs = path.resolve(o.runs ?? 'out/debug-collected'), port = Number(o.port ?? 8460);
  const server = collector({ runs, say, others: (req, res, pathname) => { if (pathname !== '/' || req.method !== 'GET') return false; res.writeHead(200, { 'content-type': 'text/plain; charset=utf-8', 'cache-control': 'no-store' }); res.end('pisco debug collector: ready\n'); return true; } });
  server.on('error', (e) => stop(`debug: port ${port}: ${e.message}`, 1));
  server.listen(port, '127.0.0.1', () => {
    say(`debug: collecting runs into ${runs}, at http://127.0.0.1:${server.address().port}`);
    say(`debug: for the computers of your tailnet: tailscale serve --bg --https=${server.address().port} http://127.0.0.1:${server.address().port}`);
    if (places.length) say(`debug: what comes is passed on to ${places.map((p) => p.name).join(', ')}`);
  });
  // what has come is passed on, a run after the other. A place that says later is waited for (it counts the files of a minute), for two
  // minutes a run; a file that still could not go is tried again the next time round
  let passing = false;
  if (places.length) setInterval(async () => { if (passing) return; passing = true; try { for (const folder of runsIn(runs)) for (const s of await sendRun({ folder, places, patience: 120_000, say })) if (s.kept || s.refused) say(`${sentLine(s)}  ${path.basename(folder)}`); } catch (e) { say(`debug: ${e.message}`); } passing = false; }, 10_000);
} else stop('node tools/debug.mjs run [options] <image> [arguments] | run --outside [options] <program> [arguments] | send [options] [<folder>...] | collect [--port <n>] [options]\n(the options: the head of tools/debug.mjs)');
