// SPDX-License-Identifier: GPL-2.0-or-later
// Raytracing pipelines for backend.js (rt/d3d12_cmd.h GPU_R_RAYS_PIPELINE, GPU_L_RAYS_DISPATCH: Direct3D 12's state objects
// and DispatchRays, DXR 1.0). A dispatch of rays is a dispatch of a compute shader made of the pipeline's shaders and of the
// shader tables it is given (rays-join.js): this has the pipelines, reads the tables, and says which shader it is and what it is
// bound to. The arguments a record has beside its shader (its local root signature's) become more parameters of the
// compute root signature, so they have to be the same for all the shaders of a dispatch.
import { GPU } from './cmd.gen.js';
import { parseState, pack, packedDigest, SIZE_SPACE, THREADS } from './rays-state.js';
const IDENTIFIER = 32, MOST = 4096, u64 = (lo, hi) => hi * 4294967296 + lo;

// shader(digest, bytes): the back end's; rootsigs, psos: its maps by id (what is made here has numbers below 0)
export function raysPipelines({ g, shader, rootsigs, psos }) {
  const states = new Map(), joined = new Map(), roots = new Map(), stats = { dispatches: 0, rays: 0, shaders: joined }; let next = -(2 ** 30);
  // the bytes a local root signature's arguments take in a record, each at a multiple of its size
  const layout = (rs) => { let at = 0; return rs.params.map((p) => { const constants = p.type === 1; if (!constants) at = Math.ceil(at / 8) * 8; const o = at; at += constants ? 4 * p.num : 8; return { p, at: o, end: at }; }); };
  return {
    states, stats,
    make(at) {
      const h = at / 4, id = g.u32[h], root = g.u32[h + 1], n = g.u32[h + 2], text = new TextDecoder().decode(g.copy(at + 16, n)), s = parseState(text), libraries = [];
      let from = at + 16 + Math.ceil(n / 4) * 4; for (const l of s.libraries) { libraries.push(g.copy(from, l.bytes)); from += Math.ceil(l.bytes / 4) * 4; }
      states.set(id, Object.assign(s, { id, root, text, libraries, made: new Map() }));
    },
    // a: a GPU_L_RAYS_DISPATCH's words. words(va, n): the bytes there (a promise). bound: { rs, args } of compute; constants(l): the
    // argument of root constants. Gives { pso, rs, args, groups }, or { why }
    async dispatch(id, a, { words, bound, constants }) {
      const s = states.get(id); if (!s) return { why: 'rays without a raytracing pipeline' };
      const [width, height, depth] = a.subarray(22, 25); if (!width || !height || !depth) return { nothing: true };
      const table = async (k) => {   // (a table of no stride is one record)
        const va = u64(a[k], a[k + 1]), size = u64(a[k + 2], a[k + 3]), stride = u64(a[k + 4], a[k + 5]) || size; if (!va || !size) return [];
        const n = Math.floor((size + stride - IDENTIFIER) / stride); if (n > MOST) return null; const w = await words(va, size - size % 4); if (!w) return null;
        return Array.from({ length: n }, (_, i) => w.subarray(i * stride / 4, Math.min((i + 1) * stride / 4, w.length)));
      };
      if (a[20] || a[21]) return { why: 'rays with callable shaders' };
      const first = await words(u64(a[0], a[1]), Math.max(IDENTIFIER, u64(a[2], a[3]))), miss = await table(4), hits = await table(10); if (!first || !miss || !hits) return { why: 'rays without their shader tables' };
      // (a record of zeros is no shader; one of another pipeline is a mistake of the app)
      const named = (r) => (r[0] === GPU.RAYS_IDENTIFIER && r[1] === id && s.names[r[2]] ? r[2] : null), raygen = named(first); if (raygen === null) return { why: 'rays without a ray generation shader' };
      const said = (l) => l.map((r) => named(r) ?? '-').join('\t'), tables = `raygen\t${raygen}\nmiss\t${said(miss)}\nhits\t${said(hits)}\n`;
      // the arguments: those of the ray generation shader's record, which the others' have to be too
      const localOf = (n) => { const x = s.names[n], names = x.kind === 'hit' ? [x.name, x.closest, x.any] : [x.name]; for (const y of names) if (s.locals.has(y)) return s.locals.get(y); return 0; };
      let local = localOf(raygen), args = first;
      for (const r of [...miss, ...hits]) {
        const n = named(r); if (n === null) continue; const l = localOf(n); if (!l) continue; if (!local) { local = l; args = r; continue; }
        const end = layout(rootsigs.get(l)).at(-1)?.end ?? 0; for (let k = 0; k < end / 4; k++) if (l !== local || r[8 + k] !== args[8 + k]) return { why: `rays whose shaders have arguments of their own (${s.names[n].name}): they have to be the same for all here` };
      }
      let made = s.made.get(tables);
      if (!made) {
        const bytes = pack(s.text, tables, s.libraries), digest = packedDigest(bytes); made = joined.get(digest); if (!made) joined.set(digest, made = { digest, cs: shader(digest, bytes) }); s.made.set(tables, made);
      }
      const global = bound.rs ?? rootsigs.get(s.root) ?? { params: [], samplers: [] }, own = local ? rootsigs.get(local) : { params: [], samplers: [] };
      let of = roots.get(global); if (!of) roots.set(global, of = new Map()); let root = of.get(own);
      if (!root) { root = { id: next--, rs: { params: [...global.params, ...own.params, { type: 1, vis: 0, reg: 0, space: SIZE_SPACE, num: 4 }], samplers: [...global.samplers, ...own.samplers] } }; rootsigs.set(root.id, root.rs); of.set(own, root); }
      const key = `${made.digest}/${root.id}`; let pso = joined.get(key); if (!pso) { pso = next--; joined.set(key, pso); psos.set(pso, { id: pso, rootId: root.id, kind: 1, cs: made.cs, csDigest: made.digest }); }
      const given = Array.from({ length: global.params.length }, (_, k) => bound.args[k]);
      for (const { p, at } of layout(own)) { const k = 8 + at / 4; given.push(p.type === 1 ? constants(args.subarray(k, k + p.num)) : p.type === 0 ? { handle: u64(args[k], args[k + 1]) } : { va: u64(args[k], args[k + 1]) }); }
      given.push(constants([width, height, depth, 0])); stats.dispatches++; stats.rays += width * height * depth;
      return { pso, root: root.id, rs: root.rs, args: given, groups: [Math.ceil(width / THREADS), Math.ceil(height / THREADS), depth] };
    },
    line: () => (stats.dispatches ? `gpu rays: ${stats.dispatches} dispatches of rays, ${stats.rays} rays begun` : ''),
  };
}
