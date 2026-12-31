// SPDX-License-Identifier: GPL-2.0-or-later
// tests/gfx/x11.mjs: an X server driven from Node, by its own protocol (no library, no xdotool): a window found by its
// title, its pixels, keys and mouse as if from real ones (the XTEST extension), and its close button's message. For
// tests/gfx/window.mjs, on an Xvfb of its own (started with -ac: no key is asked for).
import net from 'node:net';
const pad = (n) => (n + 3) & ~3;

export async function openX(display) {
  const s = net.connect(`/tmp/.X11-unix/X${display}`); let got = Buffer.alloc(0), wake = null, gone = null;
  s.on('data', (b) => { got = Buffer.concat([got, b]); wake?.(); }); s.on('error', (e) => { gone = e; wake?.(); }); s.on('close', () => { gone ??= new Error('the X server is gone'); wake?.(); });
  const take = async (n) => { while (got.length < n) { if (gone) throw gone; await new Promise((r) => { wake = r; }); } const b = got.subarray(0, n); got = got.subarray(n); return b; };
  const hello = Buffer.alloc(12); hello[0] = 0x6C; hello.writeUInt16LE(11, 2); s.write(hello);
  const head = await take(8), info = await take(4 * head.readUInt16LE(6)); if (head[0] !== 1) throw new Error('the X server refused');
  const formats = info[21], root = info.readUInt32LE(32 + pad(info.readUInt16LE(16)) + 8 * formats);
  // a request: its number, the byte after it, its words; with `reply`, the answer (events and errors before it are passed over, an error of ours thrown)
  let sent = 0;
  const ask = async (op, byte, words, more = null, reply = true) => {
    const tail = more ? Buffer.concat([more, Buffer.alloc(pad(more.length) - more.length)]) : Buffer.alloc(0), b = Buffer.alloc(4 + 4 * words.length);
    b[0] = op; b[1] = byte; b.writeUInt16LE(1 + words.length + tail.length / 4, 2); words.forEach((w, i) => b.writeUInt32LE(w >>> 0, 4 + 4 * i)); s.write(Buffer.concat([b, tail]));
    const n = ++sent & 0xFFFF; if (!reply) return null;
    for (;;) {
      const r = await take(32), of = r.readUInt16LE(2);
      if (r[0] === 1) { const rest = await take(4 * r.readUInt32LE(4)); if (of === n) return Buffer.concat([r, rest]); }
      else if (r[0] === 0) { if (of === n) throw new Error(`X error ${r[1]} for request ${op}`); }
      else if ((r[0] & 0x7F) === 35) await take(4 * r.readUInt32LE(4));   // (a generic event has more behind it)
    }
  };
  const atom = async (name) => (await ask(16, 0, [name.length], Buffer.from(name))).readUInt32LE(8);
  const test = await ask(98, 0, [5], Buffer.from('XTEST')); if (!test[8]) throw new Error('the X server has no XTEST'); const xtest = test[9];
  const fake = (type, detail, x = 0, y = 0) => ask(xtest, 2, [type | detail << 8, 0, 0, 0, 0, (x & 0xFFFF) | y << 16, 0, 0], null, false);
  const sync = () => ask(43, 0, []);   // (GetInputFocus: answered once what came before it is done)
  const x = {
    // the window of that title below the root, waited for
    async find(title, ms = 20000) {
      const name = await atom('_NET_WM_NAME');
      for (const end = Date.now() + ms; Date.now() < end; await new Promise((r) => setTimeout(r, 50))) {
        const t = await ask(15, 0, [root]), n = t.readUInt16LE(16);
        for (let i = 0; i < n; i++) {
          const w = t.readUInt32LE(32 + 4 * i); let p; try { p = await ask(20, 0, [w, name, 0, 0, 64]); } catch { continue; }
          if (p.toString('utf8', 32, 32 + p.readUInt32LE(16)) === title && (await ask(3, 0, [w]))[26] === 2) return w;   // (2: it can be seen)
        }
      }
      throw new Error(`no window "${title}"`);
    },
    async size(w) { const g = await ask(14, 0, [w]); return [g.readUInt16LE(16), g.readUInt16LE(18)]; },
    // its picture: (x, y) => [r, g, b]
    async picture(w) { const [cw, ch] = await x.size(w), g = await ask(73, 2, [w, 0, cw | ch << 16, 0xFFFFFFFF]); return { width: cw, height: ch, at: (px, py) => { const o = 32 + 4 * (py * cw + px); return [g[o + 2], g[o + 1], g[o]]; } }; },
    async focus(w) { await ask(42, 1, [w, 0], null, false); await sync(); },
    // (an X keycode is Linux's number of the key and 8; a button: 1 left, 2 middle, 3 right, 4 and 5 the wheel up and down)
    async key(code, down) { await fake(down ? 2 : 3, code + 8); await sync(); },
    async button(n, down) { await fake(down ? 4 : 5, n); await sync(); },
    async move(dx, dy) { await fake(6, 1, dx, dy); await sync(); },
    async to(px, py) { await ask(41, 0, [0, root, 0, 0, (px & 0xFFFF) | py << 16], null, false); await sync(); },
    async resize(w, cw, ch) { await ask(12, 0, [w, 4 | 8, cw, ch], null, false); await sync(); },
    // what a window manager sends for the button that closes a window
    async close(w) {
      const e = Buffer.alloc(32); e[0] = 33; e[1] = 32; e.writeUInt32LE(w, 4); e.writeUInt32LE(await atom('WM_PROTOCOLS'), 8); e.writeUInt32LE(await atom('WM_DELETE_WINDOW'), 12);
      await ask(25, 0, [w, 0], e, false); await sync();
    },
    end() { s.destroy(); },
  };
  return x;
}
