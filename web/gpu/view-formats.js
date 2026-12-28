// SPDX-License-Identifier: GPL-2.0-or-later
// What a pipeline depends on of the views its draw or dispatch has bound: the format of a typed buffer's view and where
// its first element is, a SPIR-V texel buffer's format, the format of a storage texture a pixel shader writes. They are
// a part of the pipeline's key, so they are asked for at every draw of such a pipeline, before its pipeline is known.
//
// A draw mostly has what its pipeline state's last draw had. So each binding keeps where the root signature has it, what
// it was read from last, and its part of the answer. What is kept is never taken on trust: the words the part follows
// from are read again at each draw, where they are, and the texture is asked for by its id. One that differs is worked
// out again, and the answer put together again; else it is the string it was, which the pipeline's last draw is known by
// (backend.js knownPipeline).
import { GPU } from './cmd.gen.js';

// g: the guest's memory (ring.js); res: the resources by their ids; locate(rs, kind, space, register, stage): where a
// root signature has a binding
export function viewFormats({ g, res, locate }) {
  const stats = { asked: 0, worked: 0 };   // (bindings looked at, and those worked out)
  // One binding of a pipeline state. part(d, r): what it says for the key, of the descriptor's eight words and, of a
  // texture, its resource; '': nothing. rests: 'format' where that follows from the view's format alone, 'range' where also
  // from its elements, 'texture' where from its texture and the format
  const ask = ({ kind, space, register, vis, rests, part }) => ({ kind, space, register, vis, part, texture: rests === 'texture', range: rests === 'range', want: kind === 'uav' ? GPU.D_UAV : GPU.D_SRV,
    i: 0, table: -1, format: -2, a: 0, b: 0, c: 0, d: 0, r: null, text: '' });
  return {
    stats,
    // asks: of a pipeline state (made by `all`); rs: the root signature bound, args: the root arguments
    all: (list) => ({ rs: undefined, list: list.map(ask), text: '' }),
    of(asks, rs, args) {
      const { list } = asks, u = g.u32; let same = true;   // (g.u32 with no refresh: backend.js sameSource says why)
      if (asks.rs !== rs) {
        asks.rs = rs;
        for (const x of list) { const w = rs ? locate(rs, x.kind, x.space, x.register, x.vis) : null; x.table = w?.table ?? -1; x.i = w?.i ?? 0; }
      }
      stats.asked += list.length;
      for (let k = 0; k < list.length; k++) {
        const x = list[k], a = x.table < 0 ? null : args[x.i]; let i = a ? g.gp(a.handle + GPU.DESC_BYTES * x.table) / 4 : -1;
        if (!(i >= 0 && u[i] === x.want)) i = -1;   // (nothing there, a view of another kind, or no table: an address or constants, whose handle is no number)
        const format = i < 0 ? -1 : u[i + 2], r = i >= 0 && x.texture ? res.get(u[i + 1]) ?? null : null;
        if (format === x.format && r === x.r && (!x.range || i < 0 || (u[i + 4] === x.a && u[i + 5] === x.b && u[i + 6] === x.c && u[i + 7] === x.d))) continue;
        stats.worked++; same = false; x.format = format; x.r = r;
        if (x.range && i >= 0) { x.a = u[i + 4]; x.b = u[i + 5]; x.c = u[i + 6]; x.d = u[i + 7]; }
        x.text = i < 0 ? '' : x.part(u.slice(i, i + 8), r);
      }
      if (!same) { let t = ''; for (const x of list) if (x.text) t += t ? `,${x.text}` : x.text; asks.text = t; }
      return asks.text;
    },
  };
}
