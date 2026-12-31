// SPDX-License-Identifier: GPL-2.0-or-later
// tests/view-formats.mjs: web/gpu/view-formats.js, what a pipeline is made for of the views its draw has bound, asked at
// each draw. A kept answer that is old would draw with the pipeline of another format: a wrong picture and no error.
//   - 40,000 draws of four pipeline states, between them descriptors written over where they are, tables bound elsewhere,
//     a root argument that is no table where the root signature has one, another root signature, resources made,
//     destroyed, and made again with an id that was used: each answer is the one worked out from nothing. So is a draw
//     asked for ahead, with root arguments of its own
//   - each of those alone, once: the answer changes, and what was bound before gives the answer from before
//   - the work: 1,000 draws of the same views work nothing out after the first; a view that differs costs its own
//     binding; one whose format alone counts costs nothing when its elements begin elsewhere, or when its buffer is another
const { viewFormats } = await import(new URL('../web/gpu/view-formats.js', import.meta.url));
const { GPU } = await import(new URL('../web/gpu/cmd.gen.js', import.meta.url));
const { leave } = await import(new URL('../web/leave.mjs', import.meta.url));
let fails = 0, checks = 0;
const check = (ok, what) => { checks++; if (!ok) { fails++; if (fails <= 20) console.log(`FAIL ${what}`); } };
let seed = 11; const rnd = (n) => ((seed = (Math.imul(seed, 1103515245) + 12345) & 0x7FFFFFFF) >>> 12) % n;   // (its low bits repeat soon)

// (gp: as in a 64-bit memory, where an address that is no number stays none; a 32-bit one makes it 0)
const buf = new ArrayBuffer(1 << 20), g = { u32: new Uint32Array(buf), gp: (a) => a }, res = new Map();
// a root signature: for each kind the parameter its table is, and the place of register 0 in it (vis: a stage's own)
const signature = (...params) => ({ params });
const locate = (rs, kind, space, register, vis) => { const i = rs.params.findIndex((p) => p.kind === kind && (!p.vis || !vis || p.vis === vis)); return i < 0 ? null : rs.params[i].view ? { i, view: true } : { i, table: rs.params[i].first + register }; };
const desc = (at, d) => { for (let k = 0; k < 8; k++) g.u32[at / 4 + k] = d[k] ?? 0; };

// what a binding says: every word it rests on is in it, so an old one shows
const parts = {
  format: (n) => (d) => (d[2] === 7 ? '' : `${n}=${d[2]}`),   // (7: the default, which says nothing)
  range: (n) => (d) => `${n}=${d[2]}:${d[4]}:${d[5]}:${d[6]}:${d[7]}`,
  texture: (n) => (d, r) => (r ? `${n}=${r.format}/${d[2]}` : ''),
};
const binding = (n, kind, register, vis, rests) => ({ kind, space: 0, register, vis, rests, part: parts[rests](n) });
const fromNothing = (list, rs, args) => list.map((b) => {
  const w = rs && locate(rs, b.kind, b.space, b.register, b.vis), a = w && w.table !== undefined ? args[w.i] : null; if (!a) return '';
  const at = (a.handle + 32 * w.table) / 4, d = Array.from(g.u32.subarray(at, at + 8));
  return d[0] !== (b.kind === 'uav' ? GPU.D_UAV : GPU.D_SRV) ? '' : b.part(d, res.get(d[1]) ?? null);
}).filter(Boolean).join(',');

const lists = [
  [binding('v0', 'srv', 0, 1, 'format'), binding('v1', 'srv', 1, 1, 'range'), binding('p0', 'srv', 0, 5, 'format')],
  [binding('u1', 'uav', 1, 5, 'texture'), binding('u2', 'uav', 2, 5, 'texture'), binding('p3', 'srv', 3, 5, 'range')],
  [binding('p0', 'srv', 0, 5, 'format')],
  [binding('c0', 'srv', 0, 0, 'format'), binding('c1', 'uav', 1, 0, 'range'), binding('c2', 'uav', 0, 0, 'texture')],
];
const signatures = [signature({ kind: 'srv', vis: 1, first: 0 }, { kind: 'srv', vis: 5, first: 0 }, { kind: 'uav', first: 0 }),
  signature({ kind: 'uav', first: 1 }, { kind: 'srv', vis: 5, first: 2 }, { kind: 'srv', vis: 1, first: 1 }), signature({ kind: 'srv', view: true }, { kind: 'uav', first: 0 })];
const TABLES = 12, ROOM = 8 * 32, table = (k) => ({ handle: 4096 + k * ROOM });
let nextId = 1;
const make = (id) => { res.set(id, { id, dim: 2, format: `f${rnd(5)}` }); return id; };
const some = () => { const l = [...res.keys()]; return l[rnd(l.length)]; };
const anyDesc = () => (rnd(8) === 0 ? [] : [rnd(9) === 0 ? GPU.D_CBV : rnd(2) ? GPU.D_SRV : GPU.D_UAV, rnd(12) === 0 ? 99999999 : some(), 5 + rnd(4), 1, rnd(3), 10 + rnd(2), rnd(2) * 4, rnd(2) << 16]);
for (let k = 0; k < 20; k++) make(nextId++);
for (let k = 0; k < TABLES * 8; k++) desc(4096 + 32 * k, anyDesc());

{
  const f = viewFormats({ g, res, locate }), asks = lists.map((l) => f.all(l)); let bad = 0, changed = 0; const before = [];
  const now = { rs: signatures[0], args: [table(0), table(1), table(2)] };
  for (let n = 0; n < 40000; n++) {
    switch (rnd(12)) {
    case 0: case 1: desc(4096 + 32 * rnd(TABLES * 8), anyDesc()); break;                       // written over where it is
    case 2: case 3: now.args[rnd(3)] = [undefined, { va: 4096 }, { block: 3 }][rnd(20)] ?? table(rnd(TABLES)); break;   // a table elsewhere, or an address or constants where the root signature has a table
    case 4: if (rnd(8) === 0) now.rs = rnd(12) ? signatures[rnd(3)] : undefined; break;
    case 5: make(nextId++); break;
    case 6: if (res.size > 8) res.delete(some()); break;
    case 7: make(some()); break;                                                               // the id given again, another format
    default:                                                                                   // (nothing: the draw before's)
    }
    const k = rnd(4), ahead = rnd(10) === 0 ? { rs: signatures[rnd(3)], args: [table(rnd(TABLES)), table(rnd(TABLES)), table(rnd(TABLES))] } : now;
    const got = f.of(asks[k], ahead.rs, ahead.args), want = fromNothing(lists[k], ahead.rs, ahead.args);
    if (got !== want) { bad++; if (bad <= 3) console.log(`     draw ${n}, state ${k}: ${got || '(nothing)'}, not ${want || '(nothing)'}`); }
    if (before[k] !== want) changed++; before[k] = want;
  }
  check(!bad, `the answer of a draw is the one worked out from nothing (${bad} of 40,000 differ)`);
  check(changed > 5000, `the answers changed between the draws (${changed} times)`);
  check(f.stats.worked < f.stats.asked, `not all was worked out (${f.stats.worked} of ${f.stats.asked})`);
}

// one change at a time, the count of what was worked out beside each
{
  const f = viewFormats({ g, res, locate }), a = f.all(lists[0]), b = f.all(lists[1]), [rs] = signatures, args = [table(0), table(1), table(2)];
  const v0 = 4096, v1 = 4096 + 32, p0 = 4096 + ROOM, p3 = p0 + 96, u1 = 4096 + 2 * ROOM + 32, u2 = u1 + 32;
  const tex = make(nextId++), old = res.get(tex); old.format = 'red'; const other = make(nextId++); res.get(other).format = 'blue';
  desc(v0, [GPU.D_SRV, 1, 28, 1, 3, 10]); desc(v1, [GPU.D_SRV, 1, 16, 1, 3, 10]); desc(p0, [GPU.D_SRV, 2, 7, 1, 0, 10]); desc(p3, [GPU.D_SRV, 2, 41, 1, 0, 4]);
  desc(u1, [GPU.D_UAV, tex, 28]); desc(u2, [GPU.D_UAV, other, 28]);
  const say = (asks, text, worked, what) => { const w = f.stats.worked, got = f.of(asks, rs, args); check(got === text && f.stats.worked - w === worked, `${what}: ${got}, ${f.stats.worked - w} worked out (${text}, ${worked})`); };
  say(a, 'v0=28,v1=16:3:10:0:0', 3, 'the first draw');
  { const w = f.stats.worked, n = f.stats.asked; let same = true; const first = f.of(a, rs, args); for (let k = 1; k < 1000; k++) same &&= f.of(a, rs, args) === first;
    check(same && f.stats.worked === w && f.stats.asked - n === 3000, `1,000 draws of the same views work nothing out (${f.stats.worked - w} of ${f.stats.asked - n})`); }
  desc(v0, [GPU.D_SRV, 9, 28, 1, 77, 5]); say(a, 'v0=28,v1=16:3:10:0:0', 0, 'another buffer and other elements where the format alone counts');
  desc(v1, [GPU.D_SRV, 1, 16, 1, 4, 10]); say(a, 'v0=28,v1=16:4:10:0:0', 1, 'other elements where they count');
  desc(p0, [GPU.D_SRV, 2, 24, 1, 0, 10]); say(a, 'v0=28,v1=16:4:10:0:0,p0=24', 1, 'another format, written over where it was');
  desc(p0, [GPU.D_SRV, 2, 7, 1, 0, 10]); say(a, 'v0=28,v1=16:4:10:0:0', 1, 'the format from before');
  desc(v0, []); say(a, 'v1=16:4:10:0:0', 1, 'an empty slot'); say(a, 'v1=16:4:10:0:0', 0, 'an empty slot again');
  desc(v0, [GPU.D_SRV, 1, 28, 1, 3, 10]); say(a, 'v0=28,v1=16:4:10:0:0', 1, 'the view back in it');
  args[0] = table(5); for (let k = 0; k < 8; k++) desc(4096 + 5 * ROOM + 4 * 8 * k, k ? [] : [GPU.D_SRV, 1, 28, 1, 0, 1]); desc(4096 + 5 * ROOM + 32, [GPU.D_SRV, 1, 16, 1, 4, 10]);
  say(a, 'v0=28,v1=16:4:10:0:0', 0, 'the same views in a table elsewhere');
  for (const [arg, what] of [[{ va: 4096 }, 'an address'], [{ block: 3 }, 'constants'], [undefined, 'nothing']]) {
    args[0] = arg; say(a, '', 2, `${what} where the root signature has a table`); say(a, '', 0, `${what} again`);
    args[0] = table(5); say(a, 'v0=28,v1=16:4:10:0:0', 2, `the table back after ${what}`);
  }
  say(b, 'u1=red/28,u2=blue/28,p3=41:0:4:0:0', 3, 'textures: the first draw'); say(b, 'u1=red/28,u2=blue/28,p3=41:0:4:0:0', 0, 'textures: again');
  res.delete(tex); say(b, 'u2=blue/28,p3=41:0:4:0:0', 1, 'the texture destroyed');
  res.set(tex, { id: tex, dim: 2, format: 'green' }); say(b, 'u1=green/28,u2=blue/28,p3=41:0:4:0:0', 1, 'its id given to another');
  const third = make(nextId++); res.get(third).format = 'red'; desc(u1, [GPU.D_UAV, third, 28]); say(b, 'u1=red/28,u2=blue/28,p3=41:0:4:0:0', 1, 'a texture made after, bound in its place');
}
console.log(`${checks - fails} of ${checks} checks`);
console.log(fails ? 'FAIL' : 'PASS');
leave(fails ? 1 : 0);
