// SPDX-License-Identifier: GPL-2.0-or-later
// The Android runtime's video decoders in Node (rt/android-x64/host.c, pisco.android.Media): each decoder is an ffmpeg
// process on this thread, fed the access units the guest queues (Annex B) and read for RGBA frames at the size the
// guest asked for. Each frame goes into the decoder's ring in the module's memory: {s32 written, s32 read, s32 pad[2],
// s64 pts[8]}, then 8 frames; a frame's time is the earliest of the times queued and not yet given to a frame (ffmpeg
// gives the frames in presentation order). The guest renders a frame seconds after it queued it: a frame waits here
// while the ring holds 8 the guest has not passed (`read`, the frame it chose last), and ffmpeg's output is not read
// meanwhile, so ffmpeg waits too. Needs ffmpeg on the PATH (SW_FFMPEG: another).
import { spawn } from 'node:child_process';

const VF = 8;

export function startVideo(memory, { log } = {}) {
  const decs = new Map();
  const start = (d) => {
    const fmt = d.mime === 'video/hevc' ? 'hevc' : 'h264';
    const p = spawn(process.env.SW_FFMPEG || 'ffmpeg', ['-hide_banner', '-loglevel', 'error', '-probesize', '32', '-analyzeduration', '0',
      '-f', fmt, '-i', 'pipe:0', '-vf', `scale=${d.w}:${d.h}`, '-pix_fmt', 'rgba', '-f', 'rawvideo', 'pipe:1'], { stdio: ['pipe', 'pipe', 'pipe'] });
    const size = d.w * d.h * 4; let part = [], have = 0;
    p.stdout.on('data', (b) => {
      if (d.proc !== p) return;   // (a process flushed or closed: its last frames are not this decoder's)
      part.push(b); have += b.length;
      while (have >= size) {
        const all = Buffer.concat(part), frame = all.subarray(0, size); part = [all.subarray(size)]; have -= size;
        d.pending.sort((a, b) => (a < b ? -1 : a > b ? 1 : 0));
        const pts = d.pending.length ? d.pending.shift() : (d.last ?? 0n);
        d.last = pts; d.waiting.push({ frame: Buffer.from(frame), pts });
      }
      drain(d);
    });
    p.stderr.on('data', (b) => log?.(`video ${d.id}: ${String(b).trim()}`));
    p.stdin.on('error', () => {});
    p.on('exit', (code, sig) => { if (d.proc === p) { d.proc = null; log?.(`video ${d.id}: ffmpeg ended (${code ?? sig}) after ${d.frames} frames, ${d.bytes} bytes in`); } });
    d.frames = 0; d.bytes = 0;
    d.proc = p; d.pending = []; d.waiting = [];
  };
  // the frames decoded into the ring, while it has room: the slot written next must hold a frame before `read`
  const drain = (d) => {
    clearTimeout(d.timer); d.timer = null;
    const i32 = new Int32Array(memory.buffer, d.ring, 4);
    while (d.waiting.length) {
      const n = Atomics.load(i32, 0), read = Atomics.load(i32, 1);
      if (n - VF >= read) break;
      const { frame, pts } = d.waiting.shift(), k = n % VF;
      new Uint8Array(memory.buffer, d.ring + 16 + 8 * VF + k * frame.length, frame.length).set(frame);
      new BigInt64Array(memory.buffer, d.ring + 16, VF)[k] = pts;
      Atomics.store(i32, 0, n + 1);
      if (++d.frames === 1) log?.(`video ${d.id}: first frame, at ${pts} µs`);
    }
    // (full: ffmpeg's output is left unread, and the ring looked at again in a while)
    if (d.waiting.length > 2) d.proc?.stdout.pause(); else d.proc?.stdout.resume();
    if (d.waiting.length) d.timer = setTimeout(() => drain(d), 10);
  };
  return (m) => {
    if (m.open) {
      const d = { id: m.open.id, mime: m.open.mime, w: m.open.w, h: m.open.h, ring: m.open.ring };
      decs.set(d.id, d); start(d);
      log?.(`video ${d.id}: ${d.mime}, ${d.w}x${d.h}`);
    } else if (m.queue) {
      const d = decs.get(m.queue.id); if (!d) return;
      if (!d.proc) start(d);
      if (m.queue.pts > 0n || d.pending.length || d.fed) d.pending.push(m.queue.pts);   // (the codec's configuration, at 0, makes no frame)
      if (!d.bytes) log?.(`video ${d.id}: first data, ${m.queue.data.length} bytes at ${m.queue.pts} µs`);
      d.fed = true; d.bytes += m.queue.data.length;
      d.proc.stdin.write(Buffer.from(m.queue.data));
    } else if (m.flush) {
      const d = decs.get(m.flush.id); if (!d) return;
      const p = d.proc; d.proc = null; d.fed = false; p?.stdin.end(); p?.kill();
      clearTimeout(d.timer); d.timer = null;
      start(d);
    } else if (m.close) {
      const d = decs.get(m.close.id); if (!d) return;
      decs.delete(d.id); d.proc?.stdin.end(); d.proc?.kill(); d.proc = null; clearTimeout(d.timer); clearInterval(d.every); d.waiting = [];
    }
  };
}

// The Android runtime's AAC decoders (rt/android-x64/host.c adec_*): an ffmpeg process each, fed the raw AAC frames
// the guest queues, each given an ADTS header made from the stream's AudioSpecificConfig (ffmpeg reads AAC from a
// pipe only as ADTS), read for 16-bit PCM at the rate and channels the guest configured. The PCM goes into the
// decoder's ring: {u32 written, u32 read, u32 cap, u32 pad}, then cap bytes; byte counts, which wrap. Nothing is
// written past cap bytes ahead of `read`: the PCM waits here, and ffmpeg's output is not read meanwhile.
export function startAudio(memory, { log } = {}) {
  const decs = new Map();
  // the AudioSpecificConfig's object type, sampling frequency index and channels; SBR (HE-AAC) as its AAC-LC core
  const config = (csd) => {
    if (csd.length < 2) return { profile: 2, sfi: 3, ch: 2 };
    let type = csd[0] >> 3; const sfi = ((csd[0] & 7) << 1) | (csd[1] >> 7), ch = (csd[1] >> 3) & 15;
    if (type === 5 || type === 29 || type > 4) type = 2;
    return { profile: type, sfi, ch };
  };
  const adts = (d, len) => {
    const n = len + 7, { profile, sfi, ch } = d.config;
    return Buffer.from([0xFF, 0xF1, ((profile - 1) << 6) | (sfi << 2) | (ch >> 2), ((ch & 3) << 6) | (n >> 11), (n >> 3) & 0xFF, ((n & 7) << 5) | 0x1F, 0xFC]);
  };
  const start = (d) => {
    const p = spawn(process.env.SW_FFMPEG || 'ffmpeg', ['-hide_banner', '-loglevel', 'error', '-probesize', '32', '-analyzeduration', '0',
      '-f', 'aac', '-i', 'pipe:0', '-f', 's16le', '-ac', String(d.ch), '-ar', String(d.rate), 'pipe:1'], { stdio: ['pipe', 'pipe', 'pipe'] });
    p.stdout.on('data', (b) => { if (d.proc !== p) return; d.waiting.push(b); d.out += b.length; drain(d); });
    log?.(`audio ${d.id}: ffmpeg started`);
    p.stderr.on('data', (b) => log?.(`audio ${d.id}: ${String(b).trim()}`));
    p.stdin.on('error', () => {});
    p.on('exit', (code, sig) => { if (d.proc === p) { d.proc = null; log?.(`audio ${d.id}: ffmpeg ended (${code ?? sig}) after ${d.out} bytes out`); } });
    d.proc = p; d.waiting = []; d.out ??= 0;
  };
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
    if (d.waiting.length) { d.proc?.stdout.pause(); d.timer = setTimeout(() => drain(d), 10); } else d.proc?.stdout.resume();
  };
  return (m) => {
    if (m.open) {
      const d = { id: m.open.id, rate: m.open.rate, ch: m.open.ch, ring: m.open.ring, config: config(m.open.csd), fed: 0 };
      decs.set(d.id, d); start(d);
      // every 10 s: what went in and came out, and where the ring is
      d.every = setInterval(() => {
        const u32 = new Uint32Array(memory.buffer, d.ring, 4);
        log?.(`audio ${d.id}: in 10 s ${d.fed} bytes of AAC in, ${d.out} of PCM out; the ring: ${u32[0]} written, ${u32[1]} read; ${d.waiting.length} chunks waiting`);
        d.fed = 0; d.out = 0;
      }, 10000);
      log?.(`audio ${d.id}: AAC (object type ${d.config.profile}, frequency index ${d.config.sfi}, ${d.config.ch} channels) to ${d.rate} Hz, ${d.ch} channels`);
    } else if (m.queue) {
      const d = decs.get(m.queue.id); if (!d) return;
      if (!d.proc) start(d);
      d.fed += m.queue.data.length;
      d.proc.stdin.write(Buffer.concat([adts(d, m.queue.data.length), Buffer.from(m.queue.data)]));
    } else if (m.flush) {
      const d = decs.get(m.flush.id); if (!d) return;
      const p = d.proc; d.proc = null; p?.stdin.end(); p?.kill(); clearTimeout(d.timer); d.timer = null;
      start(d);
    } else if (m.close) {
      const d = decs.get(m.close.id); if (!d) return;
      decs.delete(d.id); d.proc?.stdin.end(); d.proc?.kill(); d.proc = null; clearTimeout(d.timer); clearInterval(d.every); d.waiting = [];
    }
  };
}
