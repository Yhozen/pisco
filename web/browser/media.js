// SPDX-License-Identifier: GPL-2.0-or-later
// The Android runtime's decoders in the page (rt/android-x64/host.c; web/video-node.mjs is Node's, with ffmpeg):
// WebCodecs on the page's main thread, which has an event loop (the machine's worker is busy running the machine).
// The same rings and the same rules as Node's:
//   video  {s32 written, s32 read, s32 pad[2], s64 pts[8]}, then 8 frames of w x h RGBA; a frame waits here while
//          the ring holds 8 the guest has not passed (`read`)
//   audio  {u32 written, u32 read, u32 cap, u32 pad}, then cap bytes of 16-bit PCM; nothing past cap bytes ahead
//          of `read`
// The guest's access units are Annex B (video) and raw AAC frames with the stream's AudioSpecificConfig (audio).
const VF = 8;

// is this Annex B access unit a key frame: H.264 IDR (NAL type 5), HEVC IRAP (16 to 23)
function isKey(data, hevc) {
  for (let i = 0; i + 3 < data.length; i++) {
    if (data[i] === 0 && data[i + 1] === 0 && data[i + 2] === 1) {
      const t = hevc ? (data[i + 3] >> 1) & 63 : data[i + 3] & 31;
      if (hevc ? t >= 16 && t <= 23 : t === 5) return true;
      i += 2;
    }
  }
  return false;
}

export const videoCodec = (mime) => (mime === 'video/hevc' ? 'hvc1.1.6.L120.90' : 'avc1.640028');

export function startVideo(memory, { log } = {}) {
  const decs = new Map();
  const drain = (d) => {
    clearTimeout(d.timer); d.timer = null;
    const i32 = new Int32Array(memory.buffer, d.ring, 4);
    while (d.waiting.length) {
      const n = Atomics.load(i32, 0), read = Atomics.load(i32, 1);
      if (n - VF >= read) break;
      const { rgba, pts } = d.waiting.shift(), k = n % VF;
      new Uint8Array(memory.buffer, d.ring + 16 + 8 * VF + k * rgba.length, rgba.length).set(rgba);
      new BigInt64Array(memory.buffer, d.ring + 16, VF)[k] = pts;
      Atomics.store(i32, 0, n + 1);
      if (++d.frames === 1) log?.(`video ${d.id}: first frame, at ${pts} µs`);
    }
    feed(d);
    if (d.waiting.length) d.timer = setTimeout(() => drain(d), 10);
  };
  // the queued access units into the decoder while few frames wait (the decoder's output cannot be paused)
  const feed = (d) => {
    while (d.queue.length && d.waiting.length + d.dec.decodeQueueSize < 4 && d.dec.state === 'configured') {
      const u = d.queue.shift();
      if (!d.keyed) { if (!isKey(u.data, d.hevc)) continue; d.keyed = true; }
      const data = d.csd && isKey(u.data, d.hevc) ? concat(d.csd, u.data) : u.data;
      d.dec.decode(new EncodedVideoChunk({ type: isKey(u.data, d.hevc) ? 'key' : 'delta', timestamp: Number(u.pts), data }));
    }
  };
  const start = (d) => {
    d.canvas ??= new OffscreenCanvas(d.w, d.h); d.ctx ??= d.canvas.getContext('2d', { willReadFrequently: true });
    d.dec = new VideoDecoder({
      output: (frame) => {
        d.ctx.drawImage(frame, 0, 0, d.w, d.h);
        const rgba = d.ctx.getImageData(0, 0, d.w, d.h).data, pts = BigInt(frame.timestamp); frame.close();
        d.waiting.push({ rgba, pts }); drain(d);
      },
      error: (e) => log?.(`video ${d.id}: ${e.message}`),
    });
    d.dec.configure({ codec: videoCodec(d.mime), optimizeForLatency: true });
    d.queue = []; d.waiting = []; d.keyed = false; d.frames ??= 0;
  };
  return (m) => {
    if (m.open) {
      const d = { id: m.open.id, mime: m.open.mime, w: m.open.w, h: m.open.h, ring: m.open.ring, hevc: m.open.mime === 'video/hevc' };
      decs.set(d.id, d); start(d);
      log?.(`video ${d.id}: ${d.mime}, ${d.w}x${d.h} (WebCodecs)`);
    } else if (m.queue) {
      const d = decs.get(m.queue.id); if (!d) return;
      // the codec's configuration (SPS, PPS; at 0): kept, and put before each key frame
      if (m.queue.pts === 0n && !isKey(m.queue.data, d.hevc)) { d.csd = m.queue.data; return; }
      d.queue.push(m.queue); feed(d);
    } else if (m.flush) {
      const d = decs.get(m.flush.id); if (!d) return;
      try { d.dec.close(); } catch {}
      clearTimeout(d.timer); start(d);
    } else if (m.close) {
      const d = decs.get(m.close.id); if (!d) return;
      decs.delete(d.id); try { d.dec.close(); } catch {} clearTimeout(d.timer);
    }
  };
}

const concat = (a, b) => { const c = new Uint8Array(a.length + b.length); c.set(a); c.set(b, a.length); return c; };

export function startAudio(memory, { log } = {}) {
  const decs = new Map();
  const drain = (d) => {
    clearTimeout(d.timer); d.timer = null;
    const u32 = new Uint32Array(memory.buffer, d.ring, 4), cap = u32[2], data = new Uint8Array(memory.buffer, d.ring + 16, cap);
    while (d.waiting.length) {
      const w = Atomics.load(u32, 0), room = cap - ((w - Atomics.load(u32, 1)) >>> 0);
      if (room <= 0) break;
      let b = d.waiting[0];
      if (b.length > room) { d.waiting[0] = b.subarray(room); b = b.subarray(0, room); } else d.waiting.shift();
      const at = w % cap, first = Math.min(b.length, cap - at);
      data.set(b.subarray(0, first), at); if (b.length > first) data.set(b.subarray(first), 0);
      Atomics.store(u32, 0, (w + b.length) >>> 0);
      if (!d.told) { d.told = true; log?.(`audio ${d.id}: first PCM, ${b.length} bytes`); }
    }
    feed(d);
    if (d.waiting.length) d.timer = setTimeout(() => drain(d), 10);
  };
  const feed = (d) => {
    while (d.queue.length && d.waiting.length < 8 && d.dec.state === 'configured') {
      const u = d.queue.shift();
      d.dec.decode(new EncodedAudioChunk({ type: 'key', timestamp: Number(u.pts), data: u.data }));
    }
  };
  const start = (d) => {
    d.dec = new AudioDecoder({
      // interleaved 16-bit PCM at the guest's channels (the stream's rate: the guest configured the same)
      output: (a) => {
        const n = a.numberOfFrames, ch = d.ch, out = new Int16Array(n * ch), plane = new Float32Array(n);
        for (let c = 0; c < ch; c++) {
          a.copyTo(plane, { planeIndex: Math.min(c, a.numberOfChannels - 1), format: 'f32-planar' });
          for (let i = 0; i < n; i++) out[i * ch + c] = Math.max(-32768, Math.min(32767, Math.round(plane[i] * 32767)));
        }
        a.close(); d.waiting.push(new Uint8Array(out.buffer)); drain(d);
      },
      error: (e) => log?.(`audio ${d.id}: ${e.message}`),
    });
    d.dec.configure({ codec: 'mp4a.40.2', sampleRate: d.rate, numberOfChannels: d.ch, description: d.csd });
    d.queue = []; d.waiting = [];
  };
  return (m) => {
    if (m.open) {
      const d = { id: m.open.id, rate: m.open.rate, ch: m.open.ch, ring: m.open.ring, csd: m.open.csd };
      decs.set(d.id, d); start(d);
      log?.(`audio ${d.id}: AAC to ${d.rate} Hz, ${d.ch} channels (WebCodecs)`);
    } else if (m.queue) {
      const d = decs.get(m.queue.id); if (!d) return;
      d.queue.push(m.queue); feed(d);
    } else if (m.flush) {
      const d = decs.get(m.flush.id); if (!d) return;
      try { d.dec.close(); } catch {} clearTimeout(d.timer); start(d);
    } else if (m.close) {
      const d = decs.get(m.close.id); if (!d) return;
      decs.delete(d.id); try { d.dec.close(); } catch {} clearTimeout(d.timer);
    }
  };
}
