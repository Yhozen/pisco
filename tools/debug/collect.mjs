// SPDX-License-Identifier: GPL-2.0-or-later
// The collector: a developer's own computer takes debug runs (docs/debug-runs.md), at the addresses the Worker has and with its
// answers (cloud/README.md, "Debug runs"; tests/debug-addresses.json is sent to both). It asks for no key and counts no rate: it
// listens on this computer alone, and who else reaches it is the tailnet's to say (`tailscale serve`). It only adds: a file that is
// there stays as it was. A run is kept as its sender has it, <runs>/<run>/files/ and <run>/samples/, which tools/debug-run.mjs reads.
// Two answers are its own: 421 to a name that is not this computer's or a tailnet's, 403 to a page of another address.
import fs from 'node:fs'; import http from 'node:http'; import path from 'node:path'; import crypto from 'node:crypto'; import { pipeline } from 'node:stream';
import { MOST, placeOf } from '../../web/debug/names.js';

const text = (res, status, line, headers = {}) => { res.writeHead(status, { 'content-type': 'text/plain; charset=utf-8', 'cache-control': 'no-store', ...headers }); res.end(`${line}\n`); };
// An answer to a request whose body is not kept. `whole`: the body is read first, so that a sender still writing a file gets the
// answer and not a broken connection. A request that is wrong in itself is answered at once, as the Worker does, and its
// connection ends with the answer: the next request must not be taken for the rest of this one's body
function refuse(req, res, whole, status, line, headers = {}) {
  req.on('error', () => {});
  if (whole && !req.complete) { req.on('end', () => text(res, status, line, headers)); req.resume(); }
  else text(res, status, line, req.complete ? headers : { ...headers, connection: 'close' });
}

// What a collector answers beside the runs' addresses: that it is there (GET /), and the kits of a folder (GET /kits/<archive>:
// tools/debug.mjs kit makes them). An archive by its own name, and nothing else of the disk
export const beside = ({ kits, say = () => {} }) => (req, res, pathname) => {
  if (!['GET', 'HEAD'].includes(req.method)) return false;
  if (pathname === '/') { text(res, 200, 'pisco debug collector: ready'); return true; }
  const kit = /^\/kits\/([a-z0-9][a-z0-9.-]{0,95}\.tgz)$/.exec(pathname)?.[1]; let size = null; try { if (kit) size = fs.statSync(path.join(kits, kit)).size; } catch {} if (size === null) return false;
  res.writeHead(200, { 'content-type': 'application/gzip', 'content-length': size, 'cache-control': 'no-store' });
  if (req.method === 'HEAD') res.end(); else { say(`debug: ${kit} is fetched`); pipeline(fs.createReadStream(path.join(kits, kit)), res, () => {}); }   // (whoever fetches it may go away: the file is closed then)
  return true;
};

// The names a collector is asked by: this computer's own, and a tailnet's (`tailscale serve` passes the name it was asked by).
// A page that a browser was led to under another name (a name of somebody's that is made to mean 127.0.0.1) is not answered
const HERE = /^(127\.0\.0\.1|localhost|\[::1\]|[a-z0-9-]+(\.[a-z0-9-]+)*\.ts\.net)(:\d+)?$/i;

// What answers a request for a run's address: `taker(...)(req, res)`. A server of another kind gives it the requests that are a
// run's (tools/serve.mjs --runs: the page's own server takes the run of a game in a page).
// `least`: with fewer bytes free on the runs' disk, nothing more is kept. `others(req, res, pathname)`: what answers an address
// that is no run's file (true when it did); without it, 404. `kept({ run, kind, name })`: told of each file once it is kept.
// `hosts`: more names it is asked by (with their port, as a Host header has them). `free`: the bytes free on the runs' disk,
// `link`: what gives a file its name (both for the test)
export function taker({ runs, least = 1 << 30, say = () => {}, others = null, kept = () => {}, hosts = [], free = () => { const d = fs.statfsSync(runs); return d.bavail * d.bsize; }, link = fs.linkSync }) {
  fs.mkdirSync(runs, { recursive: true }); let promised = 0;   // (the bytes of the files that are being written now)
  const take = (req, res) => {
    // (what a request names, as it wrote it: `//` is an address of nothing, not of another computer)
    let pathname; try { ({ pathname } = new URL(req.url.startsWith('/') ? `http://debug${req.url}` : req.url)); } catch { return refuse(req, res, false, 404, 'Not found'); }
    const host = req.headers.host ?? '', origin = req.headers.origin;
    if (!HERE.test(host) && !hosts.includes(host)) return refuse(req, res, false, 421, 'Not this collector\'s name');
    // (a request a page made says where the page is from: only a page of this address may)
    if (origin !== undefined) { let from = null; try { from = new URL(origin).host; } catch {} if (from !== host) return refuse(req, res, false, 403, 'Not from this address'); }
    const at = placeOf(pathname), said = req.headers['content-length'], length = /^\d+$/.test(said ?? '') ? Number(said) : null;
    // (the cheapest check first, in the Worker's order; the body is kept only once everything else is right)
    if (!at) { if (!others?.(req, res, pathname)) refuse(req, res, false, 404, 'Not found'); return; }
    if (req.method !== 'PUT') return refuse(req, res, false, 405, 'Method not allowed', { allow: 'PUT' });
    if (length === null) return refuse(req, res, false, 411, 'Content-Length is needed');
    if (length > MOST[at.kind]) return refuse(req, res, false, 413, `At most ${MOST[at.kind]} bytes`);
    const dir = path.join(runs, at.run, at.kind), file = path.join(dir, at.name);
    const later = (why) => { say(`debug collector: ${at.run}/${at.kind}/${at.name} is not kept: ${why}`); refuse(req, res, true, 503, 'Not kept: later', { 'retry-after': '10' }); };
    try {
      if (fs.existsSync(file)) return refuse(req, res, true, 200, 'Already here');
      // (before anything is made: a folder takes room too. What is being written now is counted as written)
      if (free() - promised < least + length) return later('the disk is nearly full');
      fs.mkdirSync(dir, { recursive: true });
    } catch (e) { return later(e.message); }
    // written beside its name, and given the name once it is whole: of two of a name that come at once one is the file, and the other was there
    const part = `${file}.${crypto.randomBytes(6).toString('hex')}.part`, out = fs.createWriteStream(part); let over = false; promised += length;
    const settled = () => { if (over) return false; over = true; promised -= length; return true; }, gone = () => { try { fs.rmSync(part, { force: true }); } catch {} };   // (the answer comes after the part is gone)
    const drop = () => { if (!settled()) return false; out.destroy(); fs.rm(part, { force: true }, () => {}); return true; };
    req.on('close', () => { if (!req.complete) drop(); }); req.on('error', drop);   // (a sender that went away: nothing of it is kept)
    out.on('error', (e) => { if (drop()) later(e.message); });
    req.pipe(out).on('finish', () => {
      if (!settled()) return; let there = false;
      try {
        // (a disk without links: the name is given by a move, whole at once too. Nothing else of this program runs between the two lines)
        try { link(part, file); } catch (e) { if (e.code === 'EEXIST' || fs.existsSync(file)) there = true; else fs.renameSync(part, file); }
      } catch (e) { gone(); return later(e.message); }
      gone(); text(res, there ? 200 : 201, there ? 'Already here' : 'Kept'); if (!there) { try { kept(at); } catch (e) { say(`debug collector: ${e.message}`); } }
    });
  };
  // (nothing a request holds ends the collector: what goes wrong with one is its own answer)
  return (req, res) => { try { take(req, res); } catch (e) { say(`debug collector: ${req.method} ${req.url}: ${e.message}`); try { refuse(req, res, false, 503, 'Not kept: later', { 'retry-after': '10' }); } catch { res.destroy(); } } };
}
// A server that answers as `taker` does, and nothing else
export function collector(options) { const server = http.createServer(taker(options)); server.maxConnections = 256; return server; }
