// SPDX-License-Identifier: GPL-2.0-or-later
// node tools/shot-objects.mjs <png> [level 100] [pixels 40]: the bright things of a picture (an 8-bit RGB or RGBA PNG,
// not interlaced). Prints its size, mean colour and a count of pixels by their brightest channel (in steps of 32),
// then each group of touching pixels whose brightest channel is at least <level>, of at least <pixels> pixels: its
// centre, pixel count, width, height and mean colour, from the top. Two pictures whose post-processing differs
// (a bloom on one) still have their objects at the same places: Asteroids against Wine, docs/ezengine.md.
import fs from 'node:fs'; import zlib from 'node:zlib';
function png(file) {
  const b = fs.readFileSync(file); let p = 8, w = 0, h = 0, ch = 3; const idat = [];
  while (p < b.length) {
    const n = b.readUInt32BE(p), t = b.toString('latin1', p + 4, p + 8);
    if (t === 'IHDR') { w = b.readUInt32BE(p + 8); h = b.readUInt32BE(p + 12); if (b[p + 16] !== 8 || b[p + 20]) throw new Error('8-bit, not interlaced only'); ch = b[p + 17] === 6 ? 4 : b[p + 17] === 2 ? 3 : (() => { throw new Error('colour type ' + b[p + 17]); })(); }
    if (t === 'IDAT') idat.push(b.subarray(p + 8, p + 8 + n));
    p += 12 + n;
  }
  const raw = zlib.inflateSync(Buffer.concat(idat)), row = w * ch, out = Buffer.alloc(w * h * 3), cur = Buffer.alloc(row), prev = Buffer.alloc(row);
  for (let y = 0; y < h; y++) {
    const f = raw[y * (row + 1)], s = y * (row + 1) + 1;
    for (let x = 0; x < row; x++) {
      const a = x >= ch ? cur[x - ch] : 0, u = prev[x], c = x >= ch ? prev[x - ch] : 0; let v = raw[s + x];
      if (f === 1) v += a; else if (f === 2) v += u; else if (f === 3) v += (a + u) >> 1;
      else if (f === 4) { const pa = Math.abs(u - c), pb = Math.abs(a - c), pc = Math.abs(a + u - 2 * c); v += pa <= pb && pa <= pc ? a : pb <= pc ? u : c; }
      cur[x] = v & 255;
    }
    for (let x = 0; x < w; x++) for (let k = 0; k < 3; k++) out[(y * w + x) * 3 + k] = cur[x * ch + k];
    cur.copy(prev);
  }
  return { w, h, px: out };
}
const [file, T = '100', MIN = '40'] = process.argv.slice(2), { w, h, px } = png(file), th = +T, min = +MIN;
const on = new Uint8Array(w * h), hist = new Int32Array(8); let sum = [0, 0, 0];
for (let i = 0; i < w * h; i++) { const m = Math.max(px[i * 3], px[i * 3 + 1], px[i * 3 + 2]); hist[m >> 5]++; on[i] = m >= th ? 1 : 0; for (let k = 0; k < 3; k++) sum[k] += px[i * 3 + k]; }
console.log(`${w}x${h} mean rgb ${sum.map(v => (v / w / h).toFixed(2)).join(' ')}; brightest channel by 32s: ${Array.from(hist).join(' ')}`);
const seen = new Uint8Array(w * h), blobs = [], st = [];
for (let i = 0; i < w * h; i++) if (on[i] && !seen[i]) {
  let n = 0, sx = 0, sy = 0, c = [0, 0, 0], x0 = w, x1 = 0, y0 = h, y1 = 0; st.push(i); seen[i] = 1;
  while (st.length) {
    const j = st.pop(), x = j % w, y = (j - x) / w; n++; sx += x; sy += y; for (let k = 0; k < 3; k++) c[k] += px[j * 3 + k];
    x0 = Math.min(x0, x); x1 = Math.max(x1, x); y0 = Math.min(y0, y); y1 = Math.max(y1, y);
    for (let dy = -1; dy <= 1; dy++) for (let dx = -1; dx <= 1; dx++) { const X = x + dx, Y = y + dy; if (X < 0 || Y < 0 || X >= w || Y >= h) continue; const q = Y * w + X; if (on[q] && !seen[q]) { seen[q] = 1; st.push(q); } }
  }
  if (n >= min) blobs.push([Math.round(sx / n), Math.round(sy / n), n, x1 - x0 + 1, y1 - y0 + 1, ...c.map(v => Math.round(v / n))]);
}
blobs.sort((a, b) => a[1] - b[1] || a[0] - b[0]);
console.log(`${blobs.length} groups of ${min}+ pixels at ${th}+ (x y pixels width height r g b):`);
for (const b of blobs) console.log(b.join(' '));
