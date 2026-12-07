// SPDX-License-Identifier: GPL-2.0-or-later
// The relay a page's machine makes its network through (web/net-ws.mjs has the protocol): TCP connections and lookups
// made from this machine for the page this server sent. Only a page of this server's own origin may use it (a
// WebSocket says its page's origin; another site's page could otherwise reach this machine's network through it).
//   attachRelay(server, port, backend)  on a Node http server listening on 127.0.0.1:<port>; the connections made by
//                                       a backend of web/net-node.mjs (this machine's sockets, or a SOCKS proxy's)
//   relayLookup(req, res, port)         answers GET /net/lookup; true when it did
import dns from 'node:dns'; import crypto from 'node:crypto';

const own = (origin, port) => origin === `http://127.0.0.1:${port}` || origin === `http://localhost:${port}`;
const head = { 'Cross-Origin-Opener-Policy': 'same-origin', 'Cross-Origin-Embedder-Policy': 'require-corp', 'Cross-Origin-Resource-Policy': 'same-origin', 'Cache-Control': 'no-store' };

export function relayLookup(req, res, port) {
  const u = new URL(req.url, 'http://x'); if (u.pathname !== '/net/lookup') return false;
  // (a fetch from the page itself says it is same-origin, and so does its Origin when it sends one)
  if ((req.headers.origin && !own(req.headers.origin, port)) || (req.headers['sec-fetch-site'] && req.headers['sec-fetch-site'] !== 'same-origin')) { res.writeHead(403, head).end(); return true; }
  dns.lookup(u.searchParams.get('name') || '', { family: 4, all: true }, (err, addrs) => {
    if (err) res.writeHead(err.code === 'ENOTFOUND' || err.code === 'ENODATA' ? 404 : 502, head).end();
    else res.writeHead(200, { ...head, 'Content-Type': 'application/json' }).end(JSON.stringify(addrs.map((a) => a.address)));
  });
  return true;
}

// a WebSocket frame: fin, opcode, the payload (unmasked: the server's)
const frame = (op, data) => {
  const n = data.length, h = n < 126 ? Buffer.from([0x80 | op, n]) : n < 65536 ? Buffer.from([0x80 | op, 126, n >> 8, n & 255]) : Buffer.concat([Buffer.from([0x80 | op, 127]), (() => { const b = Buffer.alloc(8); b.writeBigUInt64BE(BigInt(n)); return b; })()]);
  return Buffer.concat([h, data]);
};

export function attachRelay(server, port, backend) {
  server.on('upgrade', (req, sock) => {
    const u = new URL(req.url, 'http://x'), key = req.headers['sec-websocket-key'];
    const host = u.searchParams.get('host') || '', p = +u.searchParams.get('port');
    if (u.pathname !== '/net/tcp' || !key || !own(req.headers.origin, port) || !/^\d{1,3}(\.\d{1,3}){3}$/.test(host) || !(p > 0 && p < 65536)) { sock.end('HTTP/1.1 403 Forbidden\r\n\r\n'); return; }
    const accept = crypto.createHash('sha1').update(key + '258EAFA5-E914-47DA-95CA-C5AB0DC85B11').digest('base64');
    sock.write(`HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Accept: ${accept}\r\n\r\n`);
    sock.setNoDelay(true);
    let done = false, paused = 0;   // (paused: by the page, 1; by the socket to the page, 2)
    const close = (code = 1000) => { if (done) return; done = true; const c = Buffer.alloc(2); c.writeUInt16BE(code); if (sock.writable) sock.end(frame(8, c)); tcp.destroy(); };
    const hold = (bit, on) => { const was = paused; paused = on ? paused | bit : paused & ~bit; if (!was && paused) tcp.pause(); else if (was && !paused) tcp.resume(); };
    const tcp = backend.connect({ host, port: p }, {
      onConnect: () => sock.write(frame(1, Buffer.from('open'))),
      onData: (b) => { if (!sock.write(frame(2, Buffer.from(b.buffer, b.byteOffset, b.byteLength)))) { hold(2, true); sock.once('drain', () => hold(2, false)); } },
      onEnd: () => { if (!done) sock.write(frame(1, Buffer.from('end'))); },
      onDrain: () => {},
      onClose: (err) => close(err ? 1011 : 1000),
    });
    // the page's frames (masked, as a client's are)
    let got = Buffer.alloc(0), parts = [], kind = 2;
    sock.on('data', (b) => {
      got = got.length ? Buffer.concat([got, b]) : b;
      for (;;) {
        if (got.length < 2) return;
        const fin = got[0] & 0x80, op = got[0] & 15; let n = got[1] & 127, at = 2;
        if (n === 126) { if (got.length < 4) return; n = got.readUInt16BE(2); at = 4; } else if (n === 127) { if (got.length < 10) return; n = Number(got.readBigUInt64BE(2)); at = 10; }
        if (!(got[1] & 0x80) || got.length < at + 4 + n) { if (!(got[1] & 0x80)) close(1002); return; }
        const mask = got.subarray(at, at + 4), data = Buffer.from(got.subarray(at + 4, at + 4 + n));
        for (let i = 0; i < n; i++) data[i] ^= mask[i & 3];
        got = got.subarray(at + 4 + n);
        if (op === 8) { close(); return; }
        if (op === 9) { sock.write(frame(10, data)); continue; }
        if (op === 10) continue;
        if (op === 1 || op === 2) kind = op;   // (a message's first frame says its kind; the rest continue it)
        parts.push(data); if (!fin) continue;
        const all = parts.length === 1 ? parts[0] : Buffer.concat(parts); parts = [];
        if (kind === 2) tcp.write(all);
        else { const t = all.toString(); if (t === 'end') tcp.end(); else if (t === 'pause') hold(1, true); else if (t === 'resume') hold(1, false); }
      }
    });
    sock.on('error', () => {}); sock.on('close', () => { done = true; tcp.destroy(); });
  });
}
