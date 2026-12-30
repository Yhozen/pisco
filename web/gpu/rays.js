// SPDX-License-Identifier: GPL-2.0-or-later
// Acceleration structures for backend.js (rt/d3d12_cmd.h GPU_L_RAYS_BUILD, GPU_D_RAYS), on a device that has them: the
// native host's (native.mjs: createBlas, createTlas, buildAccelerationStructures). A structure is known by the address
// the app builds it at. What a build reads is copied on the GPU into buffers of the structure's own first: wgpu takes
// vertices at a multiple of their stride only, and from buffers made for that.
import { GPU } from './cmd.gen.js';
const INSTANCE = 64, VERTEX = { 6: ['float32x3', 12] }, INDEX = { 57: ['uint16', 2], 42: ['uint32', 4] };
const BLAS_INPUT = 1024, MAY_UPDATE = 1;

// said(s): logs it once. What a build is given (by), of the list it is in: encoder(), its encoder, outside of a pass; temps(),
// what goes once the GPU is done; place(va, n): { r: { gpu }, offset } of n bytes the GPU reads there; words(va, n): (a
// promise of) those bytes as words, with what the GPU wrote there (null: none). A wait may begin another encoder
export function raysOf({ device, said }) {
  const at = new Map(), stats = { built: 0, updated: 0, triangles: 0, tops: 0, instances: 0, copied: 0, live: at };
  const u64 = (lo, hi) => hi * 4294967296 + lo;
  let none = null;
  // (a geometry's own transform is 3x4 by rows. wgpu 31 hands it to Metal, which then reads it by columns: gfx-rs/wgpu#11430. There it is
  // copied turned, a word at a time. Once wgpu says which it is, this goes)
  const columns = device.adapterInfo?.backend === 'metal';
  const records = device.features.has('wgpu-ray-tracing-pipelines'), recordOf = (n) => { if (n && !records) said('gpu: rays: this device takes no hit group of an instance: each has the first'); return records ? n : 0; };
  // n bytes at va in a buffer of ours (which: its name in `own`, the structure's buffers kept for its updates; null: the
  // build's alone, which then goes with the segment). Copies are of whole words: `rest` bytes come before the first
  // (least: the bytes the buffer has at least: wgpu wants the last vertex's whole stride. What lies past the end of the app's
  // buffer is zeros: vkQuake gives the number of its vertices for the highest index, one more than there are)
  const input = (by, own, which, va, n, least = 0, turned = false) => {
    const f = by.place(va, n), temps = by.temps(); if (!f) return null;
    const rest = f.offset % 4, whole = Math.ceil((rest + n) / 4) * 4, has = Math.max(whole, Math.ceil(least / 4) * 4), size = Math.min(whole, Math.floor((f.r.gpu.size - (f.offset - rest)) / 4) * 4); if (size <= 0) return null;
    let b = own?.get(which); if (!b || b.size < has) { if (b) temps.push(b); b = device.createBuffer({ size: has, usage: BLAS_INPUT | GPUBufferUsage.COPY_DST }); if (own) own.set(which, b); else temps.push(b); }
    if (turned && size === 48) for (let i = 0; i < 12; i++) by.encoder().copyBufferToBuffer(f.r.gpu, f.offset + 4 * i, b, 4 * (3 * (i % 4) + (i >> 2)), 4);
    else by.encoder().copyBufferToBuffer(f.r.gpu, f.offset - rest, b, 0, size);
    stats.copied += size; return { buffer: b, rest };
  };
  const bottom = (a, by) => {
    const to = u64(a[0], a[1]), from = u64(a[2], a[3]), flags = a[5] & 29, sizes = [], reads = [];
    for (let k = 0; k < a[6]; k++) {
      const w = a.subarray(8 + GPU.RAYS_WORDS * k, 8 + GPU.RAYS_WORDS * (k + 1)), [type, gflags, , , ixf, vf, indices, vertices] = w, v = VERTEX[vf], ix = INDEX[ixf];
      if (type !== 0) { said('gpu: rays: geometry of boxes: left out'); continue; }
      if (!v) { said(`gpu: rays: vertices of DXGI format ${vf}: left out`); continue; }
      if (!(ix ? indices : vertices) || !vertices) continue;
      sizes.push({ vertexFormat: v[0], vertexCount: vertices, ...(ix ? { indexFormat: ix[0], indexCount: indices } : {}), flags: gflags & 3 });
      reads.push({ w, v, ix, indices, vertices, transform: u64(w[2], w[3]) });
    }
    if (!sizes.length) { at.set(to, { empty: true }); return; }
    const key = JSON.stringify([flags, sizes, reads.map((r) => !!r.transform)]); let s = at.get(to);
    // (built anew where it was: wgpu would update what may be updated, and an app that asks for a build wants its speed back)
    const update = from > 0 && s?.key === key; if (s?.key !== key || s.shared || (flags & MAY_UPDATE && !update)) {   // (shared: under another address too, which keeps what it has)
      const own = s?.shared ? null : s?.own; s = { key, own: flags & MAY_UPDATE ? own ?? new Map() : null, blas: device.createBlas({ geometries: sizes, flags: flags | (reads.some((r) => r.transform) ? 32 : 0), update: !!(flags & MAY_UPDATE) }) };
      if (own && !s.own) by.temps().push(...own.values()); at.set(to, s);
    }
    const geometries = [];
    for (let k = 0; k < reads.length; k++) {
      const { w, v, ix, indices, vertices, transform } = reads[k], stride = w[12] || v[1];
      const vb = input(by, s.own, `v${k}`, u64(w[10], w[11]), stride * (vertices - 1) + v[1], stride * vertices), ib = ix ? input(by, s.own, `i${k}`, u64(w[8], w[9]), indices * ix[1]) : null, tb = transform ? input(by, s.own, `t${k}`, transform, 48, 0, columns) : null;
      if (!vb || (ix && !ib) || (transform && !tb) || vb.rest || (ib && ib.rest % ix[1]) || tb?.rest) { said('gpu: rays: geometry that is not in a buffer, or not at a whole word: its structure is empty'); at.set(to, { empty: true }); return; }
      geometries.push({ vertexBuffer: vb.buffer, firstVertex: 0, vertexStride: stride, ...(ib ? { indexBuffer: ib.buffer, firstIndex: ib.rest / ix[1] } : {}), ...(tb ? { transformBuffer: tb.buffer, transformOffset: 0 } : {}) });
      stats.triangles += (ix ? indices : vertices) / 3;
    }
    by.encoder().buildAccelerationStructures([{ blas: s.blas, geometries }]); stats[update ? 'updated' : 'built']++;
  };
  const top = async (a, by) => {
    const to = u64(a[0], a[1]), n = a[6], list = u64(a[8], a[9]), instances = [], rows = n ? await by.words(list, n * (a[10] ? 8 : INSTANCE)) : null;
    if (n && !rows) { said('gpu: rays: instances that are in no memory: a structure of nothing'); }
    const each = []; for (let k = 0; rows && k < n; k++) each.push(a[10] ? await by.words(u64(rows[2 * k], rows[2 * k + 1]), INSTANCE) : rows.subarray(k * INSTANCE / 4, (k + 1) * INSTANCE / 4));
    for (const u of each) {
      if (!u) { instances.push(null); continue; }
      const m = new Float32Array(u.buffer, u.byteOffset, 12), of = u64(u[14], u[15]), s = of ? at.get(of) : null;
      if (of && !s) said('gpu: rays: an instance of a structure that was not built: left out');
      // (flags: 1 its triangles face both ways, 2 their front counts the other way round, 4 opaque, 8 not. wgpu has the last three)
      const flags = u[13] >>> 24; instances.push(s?.blas ? { blas: s.blas, transform: m, customData: u[12] & 0xFFFFFF, mask: u[12] >>> 24, record: recordOf(u[13] & 0xFFFFFF), flags: flags >> 1 & 7 } : null);
    }
    let s = at.get(to); if (!s?.tlas || s.shared || s.room < instances.length || s.flags !== (a[5] & 28)) at.set(to, s = { flags: a[5] & 28, room: Math.max(8, Math.ceil(instances.length * 1.5)), tlas: null }), s.tlas = device.createTlas({ maxInstances: s.room, flags: s.flags });
    by.encoder().buildAccelerationStructures([], [{ tlas: s.tlas, instances }]); stats.tops++; stats.instances = Math.max(stats.instances, instances.length);
  };
  return {
    stats,
    // (a: a GPU_L_RAYS_BUILD's words)
    build: (a, by) => (a[4] === 1 ? bottom(a, by) : top(a, by)),
    // what a GPU_D_RAYS descriptor binds
    bound(va, encoder) {
      const s = va ? at.get(va) : null; if (s?.tlas) return s.tlas;
      if (va) said('gpu: rays: traced through a structure that was not built: no ray hits');
      if (!none) { none = device.createTlas({ maxInstances: 1, flags: 4 }); encoder().buildAccelerationStructures([], [{ tlas: none, instances: [] }]); }
      return none;
    },
    // (a: a GPU_L_RAYS_COPY's words. The two are one until one is built again)
    copy(a) { const s = at.get(u64(a[2], a[3])); if (!s) { said('gpu: rays: a copy of a structure that was not built'); return; } s.shared = true; at.set(u64(a[0], a[1]), s); },
    end(va) { const s = at.get(va); at.delete(va); return s?.own && !s.shared ? [...s.own.values()] : []; },
    // the memory from va on is gone, and with it the structures there (Direct3D 12 ends none by itself)
    gone(va, n) { const l = []; if (at.size) for (const k of at.keys()) if (k >= va && k < va + n) l.push(...this.end(k)); return l; },
    line: () => (stats.built + stats.tops ? `gpu rays: ${stats.built} structures of triangles built and ${stats.updated} updated (${stats.triangles} triangles), ${stats.tops} of instances (${stats.instances} at most); ${(stats.copied / 1048576).toFixed(1)} MiB copied for them; ${at.size} are there` : ''),
  };
}
