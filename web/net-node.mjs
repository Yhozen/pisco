// SPDX-License-Identifier: GPL-2.0-or-later
// A machine's network in Node (rt/microvm-x64/net.c, SW_NET=1), on the main thread: the frames the guest sends go into
// unkernel's user-mode network stack (third_party/unkernel/net.mjs, MIT), which answers ARP, DHCP, DNS and pings
// itself and makes the guest's TCP connections with this machine's sockets (TCP to the gateway, 10.0.2.2, reaches
// this machine's 127.0.0.1); the frames it sends the guest go into the machine's ring, and its bell is rung.
import { NetStack } from './third_party/unkernel/net.mjs';
import { directBackend } from './third_party/unkernel/node-net.mjs';
import net from 'node:net';

// SW_NET_SOCKS=<host>:<port>: the guest's TCP connections through a SOCKS5 proxy there (no authentication), as from
// the proxy's machine (a service that refuses this machine's address; `ssh -R <port>` makes one)
function socksBackend(proxy, log) {
  const base = directBackend(), [phost, pport] = [proxy.slice(0, proxy.lastIndexOf(':')), +proxy.slice(proxy.lastIndexOf(':') + 1)];
  return { ...base, connect({ host, port }, ev) {
    const s = net.connect({ host: phost, port: pport, allowHalfOpen: true, noDelay: true });
    let stage = 0, got = Buffer.alloc(0), closed = false; const early = [];
    s.on('connect', () => s.write(Buffer.from([5, 1, 0])));
    s.on('data', (b) => {
      if (stage === 2) { ev.onData(new Uint8Array(b.buffer, b.byteOffset, b.byteLength)); return; }
      got = Buffer.concat([got, b]);
      if (stage === 0 && got.length >= 2) {
        if (got[0] !== 5 || got[1] !== 0) { s.destroy(new Error('socks: no method')); return; }
        got = got.subarray(2); stage = 1;
        const ip = host.split('.').map(Number), req = Buffer.from([5, 1, 0, 1, ...ip, port >> 8, port & 255]); s.write(req);
      }
      if (stage === 1 && got.length >= 5) {
        const need = got[3] === 1 ? 10 : got[3] === 4 ? 22 : 7 + got[4];
        if (got.length < need) return;
        if (got[1] !== 0) { if (log) log(`net: the proxy refused ${host}:${port} (${got[1]})`); s.destroy(new Error('socks: refused')); return; }
        const rest = got.subarray(need); stage = 2; ev.onConnect();
        for (const u of early.splice(0)) s.write(u);
        if (rest.length) ev.onData(new Uint8Array(rest));
      }
    });
    s.on('end', () => ev.onEnd()); s.on('drain', () => ev.onDrain()); s.on('error', () => {});
    s.on('close', () => { if (closed) return; closed = true; ev.onClose(s.errored ?? null); });
    return {
      write: (u8) => { if (stage === 2) s.write(u8); else early.push(Buffer.from(u8)); },
      end: () => s.end(), destroy: () => { closed = true; s.destroy(); },
      pause: () => s.pause(), resume: () => s.resume(), get buffered() { return s.writableLength; },
    };
  } };
}

// ring: the NetRing's address in the module's memory ({u32 w, r, cap, bell}, then cap bytes of records: a u32 length
// and the frame, to a multiple of 4). Returns { send(frame), ring() }: ring() wakes an idle machine (keys typed too)
export function startNet(memory, ring, { log, socks } = {}) {
  const u32 = new Uint32Array(memory.buffer, ring, 4), i32 = new Int32Array(memory.buffer, ring, 4);
  const cap = u32[2], data = new Uint8Array(memory.buffer, ring + 16, cap);
  let dropped = 0;
  const bell = () => { Atomics.add(i32, 3, 1); Atomics.notify(i32, 3); };
  const put = (frame) => {
    const w = u32[0], need = 4 + ((frame.length + 3) & ~3);
    if (cap - ((w - Atomics.load(u32, 1)) >>> 0) < need) { if (dropped++ === 0 && log) log('net: the ring is full, a frame dropped'); return; }   // (TCP sends it again)
    new DataView(memory.buffer, ring + 16).setUint32(w % cap, frame.length, true);
    for (let k = 0, at = (w + 4) % cap; k < frame.length; k++, at = (at + 1) % cap) data[at] = frame[k];
    Atomics.store(u32, 0, (w + need) >>> 0);
    bell();
  };
  const stack = new NetStack({ backend: socks ? socksBackend(socks, log) : directBackend(), hostLoopback: true, log });
  stack.attach({ receiveFrame: put });
  return { send: (frame) => stack.send(frame), ring: bell };
}
