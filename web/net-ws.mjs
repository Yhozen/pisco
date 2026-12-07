// SPDX-License-Identifier: GPL-2.0-or-later
// A machine's network in the page: unkernel's stack (web/net-ring.mjs) makes the guest's TCP connections and lookups
// through the relay of the server the page came from (tools/serve.mjs, pisco's own: docs/player.md#the-network),
// which makes them from its machine. One WebSocket a connection:
//   <base>net/tcp?host=<a.b.c.d>&port=<n>   the server sends the text "open" once it is connected, then the bytes it
//                                           reads (binary), "end" when the other side has no more to send; the page
//                                           sends the bytes to write (binary), "end" (no more), "pause" and "resume"
//                                           (the guest's window is full, then has room). Either side closes the
//                                           socket to close the connection.
//   <base>net/lookup?name=<name>            a host's IPv4 addresses as a JSON list (404: no such name)
const HIGH = 1 << 20;   // (bytes waiting to go to the relay: past this the guest is told to wait, its window shrinks)

export function wsBackend(base) {
  const sockets = new Set(), ws = base.replace(/^http/, 'ws');
  return {
    connect({ host, port }, ev) {
      const s = new WebSocket(`${ws}net/tcp?host=${encodeURIComponent(host)}&port=${port}`); s.binaryType = 'arraybuffer';
      sockets.add(s);
      let open = false, closed = false, draining = null;
      const drain = () => { draining = null; if (s.bufferedAmount < HIGH / 2) ev.onDrain(); else draining = setTimeout(drain, 20); };
      s.onmessage = (e) => {
        if (typeof e.data !== 'string') { ev.onData(new Uint8Array(e.data)); return; }
        if (e.data === 'open') { open = true; ev.onConnect(); } else if (e.data === 'end') ev.onEnd();
      };
      s.onclose = (e) => {
        sockets.delete(s); clearTimeout(draining);
        if (closed) return; closed = true;
        ev.onClose(open && e.code === 1000 ? null : new Error(e.reason || `the relay closed the connection (${e.code})`));
      };
      const say = (m) => { if (s.readyState === WebSocket.OPEN) s.send(m); };
      return {
        write: (u8) => { say(u8); if (s.bufferedAmount >= HIGH && !draining) draining = setTimeout(drain, 20); },
        end: () => say('end'),
        destroy: () => { closed = true; s.close(); },
        pause: () => say('pause'), resume: () => say('resume'),
        get buffered() { return s.bufferedAmount; },
      };
    },
    async lookup(name) {
      const r = await fetch(`${base}net/lookup?name=${encodeURIComponent(name)}`);
      if (r.status === 404) throw Object.assign(new Error(`${name}: no such name`), { code: 'ENOTFOUND' });
      if (!r.ok) throw new Error(`${name}: the relay could not look it up (${r.status})`);
      return r.json();
    },
    close() { for (const s of sockets) s.close(); sockets.clear(); },
  };
}
