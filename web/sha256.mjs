// SPDX-License-Identifier: GPL-2.0-or-later
// SHA-256 (FIPS 180-4), synchronous: a worker checks a file it read by a synchronous request against the hash it is
// named by (docs/spec/image.md#an-image-over-http), where crypto.subtle's promise cannot be waited for. In pieces too
// (Sha256), which crypto.subtle does not do: the store reads a person's file of gigabytes without holding it.
const K = new Uint32Array([
  0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3,
  0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
  0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967, 0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13,
  0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85, 0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
  0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208,
  0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2]);
export class Sha256 {
  #h = new Uint32Array([0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19]);
  #w = new Uint32Array(64);
  #rest = new Uint8Array(64); // the bytes after the last whole block: #n % 64 of them
  #n = 0;
  // the next piece, a Uint8Array of any length
  update(bytes) {
    const had = this.#n % 64;
    let o = 0;
    this.#n += bytes.length;
    if (had) {
      o = Math.min(64 - had, bytes.length);
      this.#rest.set(bytes.subarray(0, o), had);
      if (had + o < 64) return this;
      this.#block(this.#rest, 0);
    }
    for (; o + 64 <= bytes.length; o += 64) this.#block(bytes, o);
    this.#rest.set(bytes.subarray(o));
    return this;
  }
  // the hash of every piece, in hex; nothing can be added after it
  hex() {
    const n = this.#n, r = n % 64;
    const tail = new Uint8Array(r < 56 ? 64 : 128); tail.set(this.#rest.subarray(0, r)); tail[r] = 0x80;
    const tv = new DataView(tail.buffer); tv.setUint32(tail.length - 8, Math.floor(n / 2 ** 29), false); tv.setUint32(tail.length - 4, (n << 3) >>> 0, false);
    for (let o = 0; o < tail.length; o += 64) this.#block(tail, o);
    return [...this.#h].map((v) => v.toString(16).padStart(8, '0')).join('');
  }
  #block(b, o) {
    const h = this.#h, w = this.#w;
    for (let i = 0; i < 16; i++, o += 4) w[i] = (b[o] << 24) | (b[o + 1] << 16) | (b[o + 2] << 8) | b[o + 3];
    for (let i = 16; i < 64; i++) {
      const x = w[i - 15], y = w[i - 2];
      w[i] = (((x >>> 7) | (x << 25)) ^ ((x >>> 18) | (x << 14)) ^ (x >>> 3)) + (((y >>> 17) | (y << 15)) ^ ((y >>> 19) | (y << 13)) ^ (y >>> 10)) + w[i - 7] + w[i - 16];
    }
    let a = h[0], c = h[2], d = h[3], e = h[4], f = h[5], g = h[6], k = h[7], bb = h[1];
    for (let i = 0; i < 64; i++) {
      const t1 = (k + (((e >>> 6) | (e << 26)) ^ ((e >>> 11) | (e << 21)) ^ ((e >>> 25) | (e << 7))) + ((e & f) ^ (~e & g)) + K[i] + w[i]) | 0;
      const t2 = ((((a >>> 2) | (a << 30)) ^ ((a >>> 13) | (a << 19)) ^ ((a >>> 22) | (a << 10))) + ((a & bb) ^ (a & c) ^ (bb & c))) | 0;
      k = g; g = f; f = e; e = (d + t1) | 0; d = c; c = bb; bb = a; a = (t1 + t2) | 0;
    }
    h[0] += a; h[1] += bb; h[2] += c; h[3] += d; h[4] += e; h[5] += f; h[6] += g; h[7] += k;
  }
}
// the hash of `bytes` (a Uint8Array), in hex
export const sha256 = (bytes) => new Sha256().update(bytes).hex();
