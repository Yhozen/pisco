// SPDX-License-Identifier: GPL-2.0-or-later
// dxbc-asm.mjs: shader model 4 and 5 assembly to a DXBC container (signatures and an SHDR or SHEX chunk; no RDEF, no
// digest a driver would check), so tests can have shaders of their own without Microsoft's compiler. The syntax is
// fxc's disassembly, with the signatures written as lines of their own:
//   ps_4_0
//   in  v0.xy   TEXCOORD 0            (ISGN: register and mask, semantic name and index, then optionally the
//   in  v1.x    SV_IsFrontFace 0 uint  component type, float by default; the system value from the name; vPrim for a
//                                      geometry shader's SV_PrimitiveID, which has no register)
//   out o0.xyzw SV_Target 0
//   dcl_input_ps linear v0.xy
//   dcl_output o0.xyzw
//   dcl_temps 1
//   mul_sat r0.xy, -|v0.xyxx|, l(0.5, 2.0, 0, 0)
//   ...
// (a geometry shader's: dcl_inputprimitive point, dcl_outputtopology trianglestrip, dcl_maxout 4, dcl_gsinstancecount 2, its inputs v[0][1],
// vPrim and vGSInstanceID)
// Operands: r0 v0 o0 x0[i] cb0[i] icb[i] t0 s0 u0 g0 l(...) oDepth null vThreadID and its kin, an index as [r0.x + 2]; a source's components a
// swizzle (.x is .xxxx), a destination's a mask. A literal with a point, an exponent, inf or nan is a float, else an
// integer, and 0x... its bits. Opcode suffixes: _sat, _z/_nz, _aoffimmi(u,v,w), resinfo's _uint/_rcpFloat,
// sync's _uglobal, _ugroup, _g and _t.
// Returns the container's bytes; assemble() throws with the line on anything it does not know.

const OPS = {
  cut: 0x09, emit: 0x13, emit_then_cut: 0x14, dcl_outputtopology: 0x5c, dcl_inputprimitive: 0x5d, dcl_maxout: 0x5e, emit_stream: 0x75, cut_stream: 0x76, emit_then_cut_stream: 0x77, dcl_stream: 0x8f, dcl_gsinstancecount: 0xce,
  add: 0x00, and: 0x01, break: 0x02, breakc: 0x03, case: 0x06, continue: 0x07, continuec: 0x08, default: 0x0a, deriv_rtx: 0x0b, deriv_rty: 0x0c,
  discard: 0x0d, div: 0x0e, dp2: 0x0f, dp3: 0x10, dp4: 0x11, else: 0x12, endif: 0x15, endloop: 0x16, endswitch: 0x17, eq: 0x18, exp: 0x19, frc: 0x1a,
  ftoi: 0x1b, ftou: 0x1c, ge: 0x1d, iadd: 0x1e, if: 0x1f, ieq: 0x20, ige: 0x21, ilt: 0x22, imad: 0x23, imax: 0x24, imin: 0x25, imul: 0x26, ine: 0x27,
  ineg: 0x28, ishl: 0x29, ishr: 0x2a, itof: 0x2b, ld: 0x2d, ld_ms: 0x2e, log: 0x2f, loop: 0x30, lt: 0x31, mad: 0x32, min: 0x33, max: 0x34, mov: 0x36,
  movc: 0x37, mul: 0x38, ne: 0x39, nop: 0x3a, not: 0x3b, or: 0x3c, resinfo: 0x3d, ret: 0x3e, retc: 0x3f, round_ne: 0x40, round_ni: 0x41, round_pi: 0x42,
  round_z: 0x43, rsq: 0x44, sample: 0x45, sample_c: 0x46, sample_c_lz: 0x47, sample_l: 0x48, sample_d: 0x49, sample_b: 0x4a, sqrt: 0x4b, switch: 0x4c,
  sincos: 0x4d, udiv: 0x4e, ult: 0x4f, uge: 0x50, umul: 0x51, umad: 0x52, umax: 0x53, umin: 0x54, ushr: 0x55, utof: 0x56, xor: 0x57,
  dcl_resource: 0x58, dcl_constantbuffer: 0x59, dcl_sampler: 0x5a, dcl_indexrange: 0x5b, dcl_input: 0x5f, dcl_input_sgv: 0x60, dcl_input_siv: 0x61,
  dcl_input_ps: 0x62, dcl_input_ps_sgv: 0x63, dcl_input_ps_siv: 0x64, dcl_output: 0x65, dcl_output_sgv: 0x66, dcl_output_siv: 0x67, dcl_temps: 0x68,
  dcl_indexabletemp: 0x69, dcl_globalflags: 0x6a, lod: 0x6c, gather4: 0x6d, sample_pos: 0x6e, sample_info: 0x6f,
  deriv_rtx_coarse: 0x7a, deriv_rtx_fine: 0x7b, deriv_rty_coarse: 0x7c, deriv_rty_fine: 0x7d, gather4_c: 0x7e, gather4_po: 0x7f, gather4_po_c: 0x80,
  rcp: 0x81, f32tof16: 0x82, f16tof32: 0x83, uaddc: 0x84, usubb: 0x85, countbits: 0x86, firstbit_hi: 0x87, firstbit_lo: 0x88, firstbit_shi: 0x89,
  ubfe: 0x8a, ibfe: 0x8b, bfi: 0x8c, bfrev: 0x8d, swapc: 0x8e,
  bufinfo: 0x79, dcl_thread_group: 0x9b, dcl_uav_raw: 0x9d, dcl_uav_structured: 0x9e, dcl_tgsm_raw: 0x9f, dcl_tgsm_structured: 0xa0, dcl_resource_raw: 0xa1, dcl_resource_structured: 0xa2,
  ld_uav_typed: 0xa3, store_uav_typed: 0xa4, ld_raw: 0xa5, store_raw: 0xa6, ld_structured: 0xa7, store_structured: 0xa8, sync: 0xbe,
};
['and', 'or', 'xor', 'cmp_store', 'iadd', 'imax', 'imin', 'umax', 'umin'].forEach((n, k) => { OPS[`atomic_${n}`] = 0xa9 + k; });
['iadd', 'and', 'or', 'xor', 'exch', 'cmp_exch', 'imax', 'imin', 'umax', 'umin'].forEach((n, k) => { OPS[`imm_atomic_${n}`] = 0xb4 + k; });
// a compute shader's inputs: their operand types
const THREAD = { vThreadID: 32, vThreadGroupID: 33, vThreadIDInGroup: 34, vThreadIDInGroupFlattened: 36 };
const STAGES = { ps: 0, vs: 1, gs: 2, hs: 3, ds: 4, cs: 5 };
// system values: signature names (D3D_NAME) and dcl_*_siv/sgv names (D3D10_SB_NAME)
const SV = { sv_position: 1, sv_clipdistance: 2, sv_culldistance: 3, sv_rendertargetarrayindex: 4, sv_viewportarrayindex: 5, sv_vertexid: 6, sv_primitiveid: 7,
  sv_instanceid: 8, sv_isfrontface: 9, sv_sampleindex: 10, sv_target: 64, sv_depth: 65, sv_coverage: 66 };
const SIV = { position: 1, clip_distance: 2, cull_distance: 3, rendertarget_array_index: 4, viewport_array_index: 5, vertex_id: 6, primitive_id: 7, instance_id: 8,
  is_front_face: 9, sampleIndex: 10 };
const INTERP = { constant: 1, linear: 2, 'linear centroid': 3, 'linear noperspective': 4, 'linear noperspective centroid': 5, 'linear sample': 6, 'linear noperspective sample': 7 };
const PRIMITIVES = { point: 1, line: 2, triangle: 3, lineadj: 6, triangleadj: 7 }, TOPOLOGIES = { pointlist: 1, linestrip: 3, trianglestrip: 5 };
const DIMS = { buffer: 1, texture1d: 2, texture2d: 3, texture2dms: 4, texture3d: 5, texturecube: 6, texture1darray: 7, texture2darray: 8, texture2dmsarray: 9, texturecubearray: 10 };
const RET = { unorm: 1, snorm: 2, sint: 3, uint: 4, float: 5 };
const XYZW = { x: 0, y: 1, z: 2, w: 3, r: 0, g: 1, b: 2, a: 3 };

const f32 = new Float32Array(1), u32 = new Uint32Array(f32.buffer);
const fbits = (x) => { f32[0] = x; return u32[0]; };
function literal(s) {
  s = s.trim();
  if (/^-?0x[0-9a-f]+$/i.test(s)) return parseInt(s, 16) >>> 0;
  if (/^[-+]?inf$/i.test(s)) return fbits(s[0] === '-' ? -Infinity : Infinity);
  if (/^nan$/i.test(s)) return 0x7fc00000;
  if (/[.e]/i.test(s)) { const v = Number(s); if (Number.isNaN(v)) throw new Error(`literal ${s}`); return fbits(v); }
  const v = Number(s); if (!Number.isInteger(v)) throw new Error(`literal ${s}`); return v >>> 0;
}
// split at commas not inside brackets or parentheses or pipes
function split(s) {
  const out = []; let d = 0, cur = '';
  for (const ch of s) { if ('[('.includes(ch)) d++; if ('])'.includes(ch)) d--; if (ch === ',' && d === 0) { out.push(cur.trim()); cur = ''; } else cur += ch; }
  if (cur.trim()) out.push(cur.trim());
  return out;
}

// one operand. kind: 'dst' (a mask), 'src' (a swizzle), 'decl' (a mask), 'rel' (one component)
function operand(text, kind) {
  let s = text.trim(), mod = 0;
  if (s.startsWith('-')) { mod |= 1; s = s.slice(1).trim(); }
  if (s.startsWith('|')) { const end = s.lastIndexOf('|'); s = s.slice(1, end) + s.slice(end + 1); mod |= 2; }
  const words = [];
  let type, idx = [], comps = null;
  if (/^l\(/.test(s)) {
    const vals = split(s.slice(2, s.lastIndexOf(')'))).map(literal);
    const tok = (vals.length === 1 ? 1 : 2) | (4 << 12);
    return [tok >>> 0, ...vals];
  }
  if (s === 'null') return [(13 << 12) >>> 0];
  if (s === 'm0') return [(16 << 12 | 1 << 20) >>> 0, 0];   // (a geometry shader's stream)
  if (s === 'vPrim' || s === 'vGSInstanceID') return [(1 | (s === 'vPrim' ? 11 : 37) << 12) >>> 0];   // (a geometry shader's primitive, and which of its instances)
  if (s === 'oDepth') return [(1 | (12 << 12)) >>> 0];
  const th = /^(vThread\w+)(?:\.([xyzw]+))?$/.exec(s);
  if (th) {
    const c = [...(th[2] || 'xyzw')].map((ch) => XYZW[ch]); while (c.length < 4) c.push(c[c.length - 1]);
    return [(THREAD[th[1]] === 36 ? 1 : kind === 'decl' ? 2 | ([...th[2]].reduce((m, ch) => m | 1 << XYZW[ch], 0) << 4) : 2 | (1 << 2) | (c[0] << 4) | (c[1] << 6) | (c[2] << 8) | (c[3] << 10)) | (THREAD[th[1]] << 12)].map((x) => x >>> 0);
  }
  const m = /^(cb|icb|x|r|v|o|t|s|u|g)(\d*)((?:\[[^\]]*\])*)(?:\.([xyzwrgba]+))?$/.exec(s);
  if (!m) throw new Error(`operand ${text}`);
  const [, kindName, num, brackets, sw] = m;
  type = { r: 0, v: 1, o: 2, x: 3, s: 6, t: 7, cb: 8, icb: 9, u: 30, g: 31 }[kindName];
  const br = [...brackets.matchAll(/\[([^\]]*)\]/g)].map((b) => b[1]);
  if (num !== '') idx.push({ imm: +num });
  for (const b of br) {
    const r = /^\s*([a-z]+\d*(?:\[[^\]]*\])?\.[xyzw])\s*(?:\+\s*(-?\d+))?\s*$/.exec(b);
    if (r) idx.push({ rel: r[1], imm: r[2] ? +r[2] : 0 });
    else idx.push({ imm: +b });
  }
  comps = sw;
  // components
  let tok;
  if (type === 6) tok = 0;
  else if (kind === 'rel') tok = 2 | (2 << 2) | (XYZW[comps] << 4);
  else if (kind === 'src' || type === 7 || ((type === 30 || type === 31) && kind === 'decl')) {
    const c = (comps || 'xyzw').split('').map((ch) => XYZW[ch]);
    while (c.length < 4) c.push(c[c.length - 1]);
    tok = 2 | (1 << 2) | (c[0] << 4) | (c[1] << 6) | (c[2] << 8) | (c[3] << 10);
  } else {
    let mask = 0; for (const ch of comps || 'xyzw') mask |= 1 << XYZW[ch];
    tok = 2 | (0 << 2) | (mask << 4);
  }
  tok |= type << 12;
  tok |= idx.length << 20;
  const tail = [];
  idx.forEach((ix, k) => {
    const rep = ix.rel ? (ix.imm ? 3 : 2) : 0;
    tok |= rep << (22 + 3 * k);
    if (!ix.rel || ix.imm) tail.push(ix.imm >>> 0);
    if (ix.rel) tail.push(...operand(ix.rel, 'rel'));
  });
  if (mod) { tok |= 1 << 31; words.push(tok >>> 0, (1 | (mod << 6)) >>> 0); } else words.push(tok >>> 0);
  return [...words, ...tail];
}

// a signature chunk: [{ name, index, sv, type, register, mask }]
function signature(es) {
  const head = 8, strAt = head + 24 * es.length, strs = []; let at = strAt;
  const names = new Map();
  for (const e of es) if (!names.has(e.name)) { names.set(e.name, at); strs.push(e.name); at += e.name.length + 1; }
  const size = (at + 3) & ~3, b = new Uint8Array(size), dv = new DataView(b.buffer);
  dv.setUint32(0, es.length, true); dv.setUint32(4, 8, true);
  es.forEach((e, k) => {
    const o = head + 24 * k;
    dv.setUint32(o, names.get(e.name), true); dv.setUint32(o + 4, e.index, true); dv.setUint32(o + 8, e.sv, true); dv.setUint32(o + 12, e.type, true);
    dv.setUint32(o + 16, e.register, true); b[o + 20] = e.mask; b[o + 21] = e.rw;
  });
  let p = strAt; for (const s of strs) { for (let i = 0; i < s.length; i++) b[p + i] = s.charCodeAt(i); p += s.length + 1; }
  return b;
}

export function assemble(text) {
  const lines = text.split('\n').map((l) => l.replace(/\/\/.*$|;.*$/, '').trim()).filter(Boolean);
  const vm = /^(ps|vs|gs|hs|ds|cs)_(\d)_(\d)$/.exec(lines[0]);
  if (!vm) throw new Error(`the first line names the stage and model (ps_4_0): ${lines[0]}`);
  const isg = [], osg = [], code = [];
  for (const line of lines.slice(1)) {
    try { one(line); } catch (e) { throw new Error(`${line}: ${e.message}`); }
  }
  function one(line) {
    const sig = /^(in|out)\s+(\S+)\s+(\w+)\s+(\d+)(?:\s+(float|uint|int))?(?:\s+used\s+([xyzw]+))?$/.exec(line);
    if (sig) {
      const [, dir, reg, name, index, ty, used] = sig;
      let register, mask = 0;
      if (reg === 'oDepth' || reg === 'vPrim') { register = 0xffffffff; mask = 1; }
      else { const r = /^[vo](\d+)\.([xyzw]+)$/.exec(reg); if (!r) throw new Error(`register ${reg}`); register = +r[1]; for (const ch of r[2]) mask |= 1 << XYZW[ch]; }
      let rw = mask; if (used !== undefined) { rw = 0; for (const ch of used) rw |= 1 << XYZW[ch]; }
      const svName = SV[name.toLowerCase()];
      const e = { name, index: +index, sv: svName && svName < 64 ? svName : 0, type: { float: 3, uint: 1, int: 2 }[ty || (svName === 9 || svName === 6 || svName === 8 || svName === 7 || svName === 10 ? 'uint' : 'float')], register, mask, rw: dir === 'out' ? (~rw & mask) & 0 : rw };
      if (dir === 'out' && svName >= 64) e.sv = 0;
      (dir === 'in' ? isg : osg).push(e);
      return;
    }
    const sp = line.indexOf(' ');
    let name = (sp < 0 ? line : line.slice(0, sp)).toLowerCase(), rest = sp < 0 ? '' : line.slice(sp + 1).trim();
    let ctl = 0, offs = null;
    const ao = /_aoffimmi\((-?\d+),(-?\d+),(-?\d+)\)/.exec(name);
    if (ao) { offs = [+ao[1], +ao[2], +ao[3]]; name = name.replace(ao[0], ''); }
    if (name.endsWith('_sat')) { ctl |= 1 << 13; name = name.slice(0, -4); }
    if (/^(if|breakc|continuec|retc|discard)_(n?z)$/.test(name)) { if (name.endsWith('_nz')) ctl |= 1 << 18; name = name.replace(/_n?z$/, ''); }
    if (name === 'resinfo_uint') { ctl |= 2 << 11; name = 'resinfo'; } else if (name === 'resinfo_rcpfloat') { ctl |= 1 << 11; name = 'resinfo'; }
    if (name === 'sample_info_uint') { ctl |= 1 << 11; name = 'sample_info'; }
    const body = [];
    if (name === 'dcl_immediateconstantbuffer') {
      // (rows(n): n rows made of their numbers, for a table too long to write down)
      const made = /^rows\((\d+)\)$/.exec(rest.trim());
      const vals = made ? Array.from({ length: 4 * made[1] }, (_, i) => Math.imul(i + 1, 0x9E3779B1) >>> 0) : [...rest.matchAll(/\{([^{}]*)\}/g)].flatMap((m) => split(m[1]).map(literal));
      code.push(0x35 | (3 << 11), vals.length + 2, ...vals);
      return;
    }
    const typed = /^dcl_(?:resource|uav_typed)_(\w+)$/.exec(name);
    if (typed && DIMS[typed[1]]) {
      const r = /^\(([^)]*)\)\s+([tu]\d+)$/.exec(rest), dim = DIMS[typed[1]];
      if (!r) throw new Error('dcl_resource_<dimension> (<type>,<type>,<type>,<type>) t<n>');
      const rt = r[1].split(',').map((x) => RET[x.trim()]);
      ctl |= dim << 11;
      body.push(...operand(r[2], 'src'), rt[0] | (rt[1] << 4) | (rt[2] << 8) | (rt[3] << 12));
      emit(name.startsWith('dcl_uav') ? 0x9c : OPS.dcl_resource, ctl, body); return;
    }
    const sync = /^sync((?:_uglobal|_ugroup|_g|_t)+)$/.exec(name);
    if (sync) { for (const f of sync[1].slice(1).split('_')) ctl |= { t: 1, g: 2, ugroup: 4, uglobal: 8 }[f] << 11; name = 'sync'; }
    const op = OPS[name];
    if (op === undefined) throw new Error(`opcode ${name}`);
    const args = split(rest);
    switch (op) {
      case 0x68: case 0x5e: case 0xce: body.push(+args[0]); break;
      case 0x5c: ctl |= TOPOLOGIES[args[0]] << 11; break;
      case 0x5d: ctl |= PRIMITIVES[args[0]] << 11; break;
      case 0x69: { const r = /^x(\d+)\[(\d+)\]$/.exec(args[0]); body.push(+r[1], +r[2], +args[1]); break; }
      case 0x6a: for (const f of args[0].split('|').map((x) => x.trim())) ctl |= { refactoringallowed: 1, enabledoubleprecisionfloatops: 2, forceearlydepthstencil: 4, enablerawandstructuredbuffers: 8 }[f.toLowerCase()] << 11; break;
      case 0x59: if ((args[1] || 'immediateIndexed').toLowerCase() === 'dynamicindexed') ctl |= 1 << 11; body.push(...operand(args[0], 'src')); break;
      case 0x5a: if ((args[1] || '').toLowerCase() === 'mode_comparison') ctl |= 1 << 11; body.push(...operand(args[0], 'src')); break;
      case 0x5b: body.push(...operand(args[0], 'decl'), +args[1]); break;
      case 0x9b: body.push(...args.map(Number)); break;
      case 0x9d: case 0x9e: case 0x9f: case 0xa0: case 0xa1: case 0xa2: body.push(...operand(args[0], 'decl'), ...args.slice(1).map(Number)); break;   // (then a structure's bytes, and how many)
      case 0x5f: case 0x65: body.push(...operand(args[0], 'decl')); break;
      case 0x60: case 0x61: case 0x66: case 0x67: body.push(...operand(args[0], 'decl'), SIV[args[1]]); break;
      case 0x62: case 0x63: case 0x64: {
        const r = /^((?:linear|constant|noperspective|centroid|sample)(?:\s+(?:linear|noperspective|centroid|sample))*)\s+(.*)$/.exec(args[0]);
        const mode = r ? INTERP[r[1]] : 0, reg = r ? r[2] : args[0];
        if (r && !mode) throw new Error(`interpolation ${r[1]}`);
        ctl |= mode << 11;
        body.push(...operand(reg, 'decl'));
        if (op !== 0x62) body.push(SIV[args[1]]);
        break;
      }
      default: {
        // destinations, then sources
        const nDst = { 0x26: 2, 0x51: 2, 0x4e: 2, 0x4d: 2, 0x84: 2, 0x85: 2, ...Object.fromEntries([0, 1, 2, 3, 4, 5, 6, 7, 8, 9].map((k) => [0xb4 + k, 2])), 0x8e: 2, 0xbe: 0 }[op] ?? (args.length && ![0x03, 0x08, 0x0d, 0x1f, 0x3f, 0x4c, 0x06].includes(op) ? 1 : 0);
        args.forEach((a, k) => body.push(...operand(a, k < nDst ? 'dst' : 'src')));
      }
    }
    emit(op, ctl, body, offs);
  }
  function emit(op, ctl, body, offs) {
    const ext = offs ? [(1 | ((offs[0] & 15) << 9) | ((offs[1] & 15) << 13) | ((offs[2] & 15) << 17)) >>> 0] : [];
    const len = 1 + ext.length + body.length;
    if (len > 127) throw new Error('instruction too long');
    code.push(((op | ctl | (len << 24) | (ext.length ? 1 << 31 : 0)) >>> 0), ...ext, ...body);
  }
  const shdr = new Uint32Array(2 + code.length);
  shdr[0] = (STAGES[vm[1]] << 16) | (+vm[2] << 4) | +vm[3]; shdr[1] = shdr.length; shdr.set(code, 2);
  const chunks = [['ISGN', signature(isg)], ['OSGN', signature(osg)], [+vm[2] >= 5 ? 'SHEX' : 'SHDR', new Uint8Array(shdr.buffer)]];
  const head = 32 + 4 * chunks.length, total = head + chunks.reduce((n, [, d]) => n + 8 + d.length, 0);
  const out = new Uint8Array(total), dv = new DataView(out.buffer);
  out.set([68, 88, 66, 67], 0); dv.setUint32(20, 1, true); dv.setUint32(24, total, true); dv.setUint32(28, chunks.length, true);
  let at = head;
  chunks.forEach(([tag, d], k) => { dv.setUint32(32 + 4 * k, at, true); for (let i = 0; i < 4; i++) out[at + i] = tag.charCodeAt(i); dv.setUint32(at + 4, d.length, true); out.set(d, at + 8); at += 8 + d.length; });
  // a digest of the rest (FNV-1a, four ways), so that each shader has a name of its own
  for (let k = 0; k < 4; k++) { let h = (0x811c9dc5 ^ k) >>> 0; for (let i = 20; i < total; i++) h = Math.imul(h ^ out[i], 0x01000193) >>> 0; dv.setUint32(4 + 4 * k, h, true); }
  return out;
}
// a text of several shaders (each beginning with its stage line) to containers
export function assembleAll(text) {
  const parts = text.split(/^(?=(?:ps|vs|gs|hs|ds|cs)_\d_\d\s*$)/m).filter((p) => /^(ps|vs|gs|hs|ds|cs)_\d_\d/.test(p.trim()));
  return parts.map((p) => assemble(p));
}
