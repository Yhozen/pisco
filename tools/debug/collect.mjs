// SPDX-License-Identifier: GPL-2.0-or-later
// The collector: a developer's own computer takes debug runs (docs/debug-runs.md), at the addresses the Worker has and with its
// answers (cloud/README.md, "Debug runs"; tests/debug-addresses.json is sent to both). It asks for no key and counts no rate: it
// listens on this computer alone, and who else reaches it is the tailnet's to say (`tailscale serve`). It only adds: a file that is
// there stays as it was. A run is kept as its sender has it, <runs>/<run>/files/ and <run>/samples/, which tools/debug-run.mjs reads.
import fs from 'node:fs'; import http from 'node:http'; import path from 'node:path'; import crypto from 'node:crypto';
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

// `least`: with fewer bytes free on the runs' disk, nothing more is kept. `others(req, res, pathname)`: what answers an address
// that is no run's file (true when it did); without it, 404
export function collector({ runs, least = 1 << 30, say = () => {}, others = null }) {
  fs.mkdirSync(runs, { recursive: true });
  return http.createServer((req, res) => {
    const { pathname } = new URL(req.url, 'http://debug'), at = placeOf(pathname), said = req.headers['content-length'], length = /^\d+$/.test(said ?? '') ? Number(said) : null;
    // (the cheapest check first, in the Worker's order; the body is kept only once everything else is right)
    if (!at) { if (!others?.(req, res, pathname)) refuse(req, res, false, 404, 'Not found'); return; }
    if (req.method !== 'PUT') return refuse(req, res, false, 405, 'Method not allowed', { allow: 'PUT' });
    if (length === null) return refuse(req, res, false, 411, 'Content-Length is needed');
    if (length > MOST[at.kind]) return refuse(req, res, false, 413, `At most ${MOST[at.kind]} bytes`);
    const dir = path.join(runs, at.run, at.kind), file = path.join(dir, at.name);
    const later = (why) => { say(`debug collector: ${at.run}/${at.kind}/${at.name} is not kept: ${why}`); refuse(req, res, true, 503, 'Not kept: later', { 'retry-after': '10' }); };
    try {
      if (fs.existsSync(file)) return refuse(req, res, true, 200, 'Already here');
      fs.mkdirSync(dir, { recursive: true });
      const disk = fs.statfsSync(dir); if (disk.bavail * disk.bsize < least + length) return later('the disk is nearly full');
    } catch (e) { return later(e.message); }
    // written beside its name, and given the name once it is whole: of two of a name that come at once one is the file, and the other was there
    const part = `${file}.${crypto.randomBytes(6).toString('hex')}.part`, out = fs.createWriteStream(part); let over = false;
    const drop = () => { if (over) return false; over = true; out.destroy(); fs.rm(part, { force: true }, () => {}); return true; };
    req.on('close', () => { if (!req.complete) drop(); }); req.on('error', drop);   // (a sender that went away: nothing of it is kept)
    out.on('error', (e) => { if (drop()) later(e.message); });
    req.pipe(out).on('finish', () => {
      if (over) return; over = true; let there = false;
      try {
        try { fs.linkSync(part, file); } catch (e) { if (e.code === 'EEXIST') there = true; else fs.copyFileSync(part, file, fs.constants.COPYFILE_EXCL); }   // (a disk without links)
      } catch (e) { fs.rmSync(part, { force: true }); if (e.code !== 'EEXIST') return later(e.message); there = true; }
      fs.rmSync(part, { force: true }); text(res, there ? 200 : 201, there ? 'Already here' : 'Kept');
    });
  });
}
