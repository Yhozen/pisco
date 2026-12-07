// SPDX-License-Identifier: GPL-2.0-or-later
// The software HEVC decoder (web/hevc/hevc.wasm: libde265, web/hevc/build.sh) for a browser whose WebCodecs has none,
// in a worker of its own: web/browser/media.js sends it Annex B access units, it sends back pictures as RGBA at the
// ring's size, each with its time.
//   in:  { open: { url, w, h } }, { unit: { data, pts } }, { reset: true }
//   out: { ready: true } or { failed: message }, { picture: { rgba, pts } }, { done: n } (units decoded so far)
let x = null, mem = null, ctx = 0, out = 0, ptsAt = 0, buf = 0, cap = 0, w = 0, h = 0, done = 0;
// what libde265 asks of WASI: a clock, and writes that go nowhere
const wasi = {
  clock_time_get: (id, prec, at) => { new DataView(mem.buffer).setBigUint64(at, BigInt(Math.round(performance.now() * 1e6)), true); return 0; },
  fd_write: (fd, iov, n, at) => { const dv = new DataView(mem.buffer); let t = 0; for (let i = 0; i < n; i++) t += dv.getUint32(iov + 8 * i + 4, true); dv.setUint32(at, t, true); return 0; },
  fd_close: () => 0, fd_fdstat_get: () => 8, fd_prestat_get: () => 8, fd_prestat_dir_name: () => 8, fd_seek: () => 8,
  proc_exit: (c) => { throw new Error(`the HEVC decoder exited (${c})`); },
};
onmessage = async ({ data: m }) => {
  if (m.open) {
    try {
      const { instance } = await WebAssembly.instantiateStreaming(fetch(m.open.url), { wasi_snapshot_preview1: wasi });
      x = instance.exports; mem = x.memory; x._initialize();
      w = m.open.w; h = m.open.h; ctx = x.hevc_new(); out = x.hevc_alloc(w * h * 4); ptsAt = x.hevc_alloc(8);
      postMessage({ ready: true });
    } catch (e) { postMessage({ failed: e.message }); }
  } else if (m.unit && x) {
    const n = m.unit.data.length;
    if (n > cap) { if (buf) x.hevc_release(buf); cap = n * 2; buf = x.hevc_alloc(cap); }
    new Uint8Array(mem.buffer, buf, n).set(m.unit.data);
    x.hevc_push(ctx, buf, n, BigInt(m.unit.pts));
    while (x.hevc_picture(ctx, out, w, h, ptsAt)) {
      const rgba = new Uint8Array(mem.buffer, out, w * h * 4).slice(), pts = new BigInt64Array(mem.buffer, ptsAt, 1)[0];
      postMessage({ picture: { rgba, pts } }, [rgba.buffer]);
    }
    postMessage({ done: ++done });
  } else if (m.reset && x) x.hevc_reset(ctx);
};
