// SPDX-License-Identifier: GPL-2.0-or-later
// dxbc-gen.mjs: random shaders in the assembly of dxbc-asm.mjs, for the differential check (diffcheck.mjs --random):
// arithmetic of every kind the translator knows on inputs, constants and literals (modifiers and saturation
// included), comparisons and their masks, integer and bit operations, conversions, branches, loops with counters,
// switches, discards, register-indexed constants, inputs and outputs (dcl_indexRange), an immediate constant buffer,
// arrays (x0[8]: some of constants alone, some not), sampling of 2D, 3D, cube and array textures (with offsets, levels, comparisons), lod, ld, resinfo and derivatives.
// generate(seed) -> { text, stage }: the same seed, the same shader.

function rng(seed) { let s = (seed >>> 0) || 1; return () => { s ^= s << 13; s >>>= 0; s ^= s >>> 17; s ^= s << 5; s >>>= 0; return s / 4294967296; }; }

export function generate(seed) {
  const r = rng(seed * 2654435761 + 12345), pick = (a) => a[Math.floor(r() * a.length)], chance = (p) => r() < p, int = (a, b) => a + Math.floor(r() * (b - a + 1));
  const stage = chance(0.35) ? 'vs' : 'ps', sm5 = chance(0.5), T = 6;
  const L = [];
  const C = 'xyzw';
  const swz = () => (chance(0.3) ? '.' + pick(C) : '.' + Array.from({ length: 4 }, () => pick(C)).join(''));
  const mask = () => { let m = ''; for (const c of C) if (chance(0.5)) m += c; return '.' + (m || pick(C)); };
  const fl = () => pick(['0.5', '1.0', '-1.0', '2.0', '0.25', '3.0', '-0.75', '10.0', '0.0', '1e-3', '100.0', '-2.5', '0.333333']);
  const lit4 = (f) => `l(${[0, 1, 2, 3].map(f).join(', ')})`;
  const nIn = 4, cbN = 8;
  const tex = [], decls = [], sig = [];
  // the inputs
  if (stage === 'ps') {
    sig.push('in  v0.xyzw SV_Position 0');
    for (let k = 1; k <= nIn; k++) sig.push(`in  v${k}.xyzw TEXCOORD ${k}${k === nIn ? ' uint' : ''}`);
    decls.push('dcl_input_ps_siv linear noperspective v0.xyzw, position');
    for (let k = 1; k < nIn; k++) decls.push(`dcl_input_ps ${pick(['linear', 'linear', 'linear noperspective', 'linear centroid'])} v${k}.xyzw`);
    decls.push(`dcl_input_ps constant v${nIn}.xyzw`);
    sig.push('out o0.xyzw SV_Target 0', 'out o1.xyzw SV_Target 1');
  } else {
    for (let k = 0; k < nIn; k++) sig.push(`in  v${k}.xyzw TEXCOORD ${k}${k === nIn - 1 ? ' uint' : ''}`);
    sig.push(`in  v${nIn}.x SV_VertexID 0`);
    for (let k = 0; k < nIn; k++) decls.push(`dcl_input v${k}.xyzw`);
    decls.push(`dcl_input_sgv v${nIn}.x, vertex_id`);
    sig.push('out o0.xyzw SV_Position 0', 'out o1.xyzw TEXCOORD 0', 'out o2.xyzw TEXCOORD 1');
  }
  const indexRange = chance(0.25);
  decls.push(`dcl_constantbuffer cb0[${cbN}], dynamicIndexed`);
  const icb = chance(0.2);
  if (icb) decls.push(`dcl_immediateConstantBuffer { ${Array.from({ length: 6 }, () => `{ ${[0, 1, 2, 3].map(() => (chance(0.5) ? fl() : String(int(-3, 9)))).join(', ')} }`).join(', ')} }`);
  // textures: a few, of kinds the check makes
  const kinds = ['texture2d', 'texture2d', 'texture3d', 'texturecube', 'texture2darray', 'texture1d'];
  const nTex = stage === 'ps' ? int(0, 3) : int(0, 2);
  for (let k = 0; k < nTex; k++) {
    const dim = pick(kinds), ty = chance(0.15) && dim !== 'texturecube' ? pick(['uint', 'sint']) : 'float', cmp = ty === 'float' && (dim === 'texture2d' || dim === 'texturecube' || dim === 'texture2darray') && chance(0.25);
    tex.push({ dim, ty, cmp, reg: k, samp: k });
    decls.push(`dcl_sampler s${k}, ${cmp ? 'mode_comparison' : 'mode_default'}`);
    decls.push(`dcl_resource_${dim} (${ty},${ty},${ty},${ty}) t${k}`);
  }
  if (stage === 'ps') { decls.push('dcl_output o0.xyzw', 'dcl_output o1.xyzw'); }
  else { decls.push('dcl_output_siv o0.xyzw, position', 'dcl_output o1.xyzw', 'dcl_output o2.xyzw'); }
  if (indexRange) decls.push(stage === 'ps' ? `dcl_indexrange v1.xyzw, 3` : `dcl_indexrange o1.xyzw, 2`);
  const discards = stage === 'ps' && chance(0.3);
  decls.push(`dcl_temps ${T}`);
  // registers: r0..r3 values, r4 integers, r5 loop counters
  const src = (allowInt = true) => {
    const mod = chance(0.15) ? pick(['-', '|', '-|']) : '';
    let reg;
    const x = r();
    if (x < 0.45) reg = `r${int(0, 3)}${swz()}`;
    else if (x < 0.6) reg = `v${stage === 'ps' ? int(1, nIn - 1) : int(0, nIn - 2)}${swz()}`;
    else if (x < 0.75) reg = `cb0[${int(0, cbN - 1)}]${swz()}`;
    else if (x < 0.85 && allowInt) reg = `r4${swz()}`;
    else if (x < 0.9 && stage === 'ps') reg = `v0${swz()}`;
    else return chance(0.5) ? `l(${fl()})` : lit4(fl);
    if (mod === '|') return `|${reg}|`; if (mod === '-|') return `-|${reg}|`; return mod + reg;
  };
  const isrc = () => (chance(0.4) ? `r4${swz()}` : chance(0.3) ? `v${stage === 'ps' ? nIn : nIn - 1}${swz()}` : chance(0.5) ? `l(${int(-5, 40)})` : `cb0[${int(0, cbN - 1)}]${swz()}`);
  const dst = () => `r${int(0, 3)}${mask()}`;
  const sat = () => (chance(0.15) ? '_sat' : '');
  const coords = (dim) => (dim === 'texture1d' ? 1 : dim === 'texture2d' ? 2 : 3);
  const body = [];
  // initial values
  for (let k = 0; k < 4; k++) body.push(`mov r${k}.xyzw, ${stage === 'ps' ? `v${1 + (k % (nIn - 1))}.${pick(['xyzw', 'yzwx', 'wzyx'])}` : `v${k % (nIn - 1)}.xyzw`}`);
  body.push(`mov r4.xyzw, ${stage === 'ps' ? `v${nIn}.xyzw` : `v${nIn - 1}.xyzw`}`, 'mov r5.xyzw, l(0, 0, 0, 0)');
  const filled = body.length;   // (where an array is filled, below)
  let depth = 0, loops = 0;
  const arith = () => {
    const k = r();
    if (k < 0.3) { const op = pick(['add', 'mul', 'min', 'max', 'div', 'lt', 'ge', 'eq', 'ne']); body.push(`${op}${['lt', 'ge', 'eq', 'ne'].includes(op) ? '' : sat()} ${dst()}, ${src()}, ${src()}`); }
    else if (k < 0.4) body.push(`mad${sat()} ${dst()}, ${src()}, ${src()}, ${src()}`);
    else if (k < 0.47) body.push(`${pick(['dp2', 'dp3', 'dp4'])}${sat()} r${int(0, 3)}.${pick(C)}, ${src()}, ${src()}`);
    else if (k < 0.57) body.push(`${pick(['frc', 'round_ne', 'round_ni', 'round_pi', 'round_z', 'rsq', 'sqrt', 'exp', 'log', 'mov', 'mov'])}${sat()} ${dst()}, ${src()}`);
    else if (k < 0.6) body.push(`sincos ${chance(0.5) ? dst() : 'null'}, ${chance(0.7) ? dst() : 'null'}, ${src()}`);
    else if (k < 0.66) body.push(`movc${sat()} ${dst()}, ${chance(0.5) ? `r4${swz()}` : src()}, ${src()}, ${src()}`);
    else if (k < 0.76) { const op = pick(['iadd', 'imul', 'ishl', 'ishr', 'ushr', 'and', 'or', 'xor', 'imin', 'imax', 'umin', 'umax', 'ieq', 'ine', 'ilt', 'ige', 'ult', 'uge']); body.push(op === 'imul' ? `imul null, r4${mask()}, ${isrc()}, ${isrc()}` : `${op} r4${mask()}, ${isrc()}, ${isrc()}`); }
    else if (k < 0.8) body.push(`${pick(['not', 'ineg'])} r4${mask()}, ${isrc()}`);
    else if (k < 0.85) body.push(`${pick(['ftoi', 'ftou'])} r4${mask()}, ${src(false)}`);
    else if (k < 0.89) body.push(`${pick(['itof', 'utof'])} ${dst()}, ${isrc()}`);
    else if (k < 0.91) body.push(`udiv r4${mask()}, ${chance(0.5) ? 'null' : `r4${mask()}`}, ${isrc()}, ${isrc()}`);
    else if (k < 0.95 && sm5) {
      const op = pick(['rcp', 'f32tof16', 'f16tof32', 'countbits', 'firstbit_hi', 'firstbit_lo', 'firstbit_shi', 'bfrev', 'ubfe', 'ibfe', 'bfi', 'swapc', 'uaddc', 'usubb']);
      if (op === 'rcp') body.push(`rcp${sat()} ${dst()}, ${src()}`);
      else if (op === 'f32tof16') body.push(`f32tof16 r4${mask()}, ${src(false)}`);
      else if (op === 'f16tof32') body.push(`f16tof32 ${dst()}, ${isrc()}`);
      else if (op === 'ubfe' || op === 'ibfe') body.push(`${op} r4${mask()}, ${isrc()}, ${isrc()}, ${isrc()}`);
      else if (op === 'bfi') body.push(`bfi r4${mask()}, ${isrc()}, ${isrc()}, ${isrc()}, ${isrc()}`);
      else if (op === 'swapc') body.push(`swapc r${int(0, 1)}${mask()}, r${int(2, 3)}${mask()}, r4${swz()}, ${src()}, ${src()}`);
      else if (op === 'uaddc' || op === 'usubb') body.push(`${op} r4${mask()}, ${chance(0.5) ? 'null' : `r5.${pick('yzw')}`}, ${isrc()}, ${isrc()}`);
      else body.push(`${op} r4${mask()}, ${isrc()}`);
    } else if (k < 0.97 && stage === 'ps') body.push(`${pick(sm5 ? ['deriv_rtx', 'deriv_rty', 'deriv_rtx_coarse', 'deriv_rtx_fine', 'deriv_rty_coarse', 'deriv_rty_fine'] : ['deriv_rtx', 'deriv_rty'])} ${dst()}, ${src(false)}`);
    else if (k < 0.985) { body.push(`and r5.w, r4.${pick(C)}, l(7)`); body.push(chance(0.5) ? `mov ${dst()}, cb0[r5.w + 0]${swz()}` : `add ${dst()}, -cb0[r5.w + 0]${swz()}, ${src()}`); }
    else if (icb) { body.push(`and r5.w, r4.${pick(C)}, l(7)`); body.push(`mov ${dst()}, icb[r5.w + ${int(0, 2)}]${swz()}`); }
    else if (indexRange && stage === 'ps') { body.push(`and r5.w, r4.${pick(C)}, l(1)`); body.push(`mov ${dst()}, v[r5.w + ${int(1, 2)}]${swz()}`); }
    else body.push(`mul ${dst()}, ${src()}, ${src()}`);
  };
  const sampleOp = () => {
    if (!tex.length) return arith();
    const t = pick(tex), n = coords(t.dim), c = `r${int(0, 3)}${swz()}`, ret = t.ty === 'float' ? `r${int(0, 3)}${mask()}` : `r4${mask()}`;
    const off = (t.dim === 'texture2d' || t.dim === 'texture3d' || t.dim === 'texture2darray' || t.dim === 'texture1d') && chance(0.3) ? `_aoffimmi(${int(-2, 2)},${t.dim === 'texture1d' ? 0 : int(-2, 2)},${t.dim === 'texture3d' ? int(-1, 1) : 0})` : '';
    const k = r();
    if (t.ty !== 'float' || (k < 0.15 && t.dim !== 'texturecube')) {
      if (t.dim === 'texturecube' || t.cmp) return arith();
      // ld: integer coordinates and level
      body.push(`and r4.xyzw, r4.xyzw, l(7, 3, 1, 1)`);
      body.push(`ld${off} ${ret}, r4.xyzw, t${t.reg}.${pick(['xyzw', 'xxxx', 'wzyx'])}`);
      return;
    }
    if (k < 0.25) { const m = pick(['', '_uint', '_rcpFloat']); body.push(`resinfo${m} ${m === '_uint' ? 'r4' : `r${int(0, 3)}`}${mask()}, l(${int(0, 2)}), t${t.reg}.${pick(['xyzw', 'xyxx', 'wzyx'])}`); return; }
    if (t.cmp) { body.push(`${stage === 'ps' && chance(0.5) ? 'sample_c' : 'sample_c_lz'}${t.dim === 'texturecube' ? '' : off} ${ret.replace(/\..*/, '.' + pick(C))}, ${c}, t${t.reg}.xxxx, s${t.samp}, ${src(false).replace(/^l\(([^,]*),.*\)$/, 'l($1)')}`); return; }
    if (k > 0.94 && stage === 'ps') { body.push(`lod r${int(0, 3)}${mask()}, ${c}, t${t.reg}.${pick(['xyzw', 'yyyy', 'xxxx', 'yxzw'])}, s${t.samp}`); return; }
    const variants = stage === 'ps' ? ['sample', 'sample_l', 'sample_b', 'sample_d'] : ['sample_l'];
    const v = t.dim === 'texture1d' ? (stage === 'ps' ? 'sample' : null) : pick(variants);   // (WGSL samples 1D textures only plainly)
    if (!v) return arith();
    const cube = t.dim === 'texturecube';
    const o2 = cube ? '' : off;
    if (v === 'sample') body.push(`sample${o2} ${ret}, ${c}, t${t.reg}.${pick(['xyzw', 'wzyx', 'xxxx'])}, s${t.samp}`);
    else if (v === 'sample_l') body.push(`sample_l${o2} ${ret}, ${c}, t${t.reg}.xyzw, s${t.samp}, ${src(false)}`);
    else if (v === 'sample_b') body.push(`sample_b${o2} ${ret}, ${c}, t${t.reg}.xyzw, s${t.samp}, ${src(false)}`);
    else body.push(`sample_d${o2} ${ret}, ${c}, t${t.reg}.xyzw, s${t.samp}, ${src(false)}, ${src(false)}`);
    void n;
  };
  const block = (n) => {
    for (let i = 0; i < n; i++) {
      const k = r();
      if (k < 0.08 && depth < 2) { depth++; body.push(`if_${pick(['z', 'nz'])} r4.${pick(C)}`); block(int(1, 4)); if (chance(0.5)) { body.push('else'); block(int(1, 3)); } body.push('endif'); depth--; }
      else if (k < 0.12 && depth < 2 && loops < 2) {
        depth++; loops++;
        const ctr = `r5.${'xy'[loops - 1]}`;
        body.push(`mov ${ctr}, l(0)`, 'loop', `uge r5.z, ${ctr}, l(${int(1, 5)})`, 'breakc_nz r5.z');
        block(int(1, 4));
        if (chance(0.3)) body.push(`ilt r5.z, r4.${pick(C)}, l(${int(0, 4)})`, `${pick(['breakc_nz', 'continuec_nz'])} r5.z`.replace('continuec_nz r5.z', `iadd ${ctr}, ${ctr}, l(1)\ncontinuec_nz r5.z`));
        body.push(`iadd ${ctr}, ${ctr}, l(1)`, 'endloop');
        depth--; loops--;
      } else if (k < 0.14 && depth < 2) {
        depth++;
        body.push(`and r5.w, r4.${pick(C)}, l(3)`, 'switch r5.w');
        const cases = [0, 1, 2, 3].filter(() => chance(0.6));
        for (const cv of cases) { body.push(`case l(${cv})`); if (chance(0.3)) continue; block(int(1, 2)); body.push('break'); }
        body.push('default'); block(1); body.push('break', 'endswitch');
        depth--;
      } else if (k < 0.16 && discards) body.push(`discard_${pick(['z', 'nz'])} r4.${pick(C)}`);
      else if (k < 0.3) sampleOp();
      else arith();
    }
  };
  block(int(6, 24));
  // an array of eight rows, from a sequence of its own (a seed without one gives the shader it gave before there were
  // any): filled with constants, all or some of it, in place 1 to 3 also from a register, in a branch, or after a read
  const rx = rng(seed * 1597334677 + 99), of = (a) => a[Math.floor(rx() * a.length)];
  if (rx() < 0.3) {
    decls.push('dcl_indexabletemp x0[8], 4');
    const kind = of([0, 0, 0, 1, 2, 3]), sw = () => '.' + Array.from({ length: 4 }, () => of([...C])).join(''), val = () => of(['0.5', '1.0', '-2.0', '7', '-3', '0.25', '100.0', '0']);
    const row = () => (rx() < 0.2 ? `l(${val()})` : `l(${[0, 1, 2, 3].map(val).join(', ')})`), at = () => Math.floor(rx() * 8);
    const read = () => (rx() < 0.7 ? [`and r5.w, r4.${of([...C])}, l(7)`, `${of(['mov', 'mov_sat'])} r${of([0, 1, 2, 3])}.${of(['xyzw', 'x', 'yw', 'xyz'])}, ${of(['', '-'])}x0[r5.w + 0]${sw()}`] : [`mov r${of([0, 1, 2, 3])}.xyzw, x0[${at()}]${sw()}`]);
    const fill = []; for (let k = 0; k < 8; k++) if (rx() < 0.85) fill.push(`mov x0[${k}].${of(['xyzw', 'xyzw', 'x', 'yz', 'w'])}, ${row()}`);
    if (kind === 1) fill.push(`mov x0[${at()}].${of(['xyzw', 'y'])}, r${of([0, 1, 2, 3])}${sw()}`);
    if (kind === 2) fill.push(`if_nz r4.${of([...C])}`, `mov x0[${at()}].xyzw, ${row()}`, 'endif');
    if (kind === 3) fill.push(...read(), `mov x0[${at()}].xyzw, ${row()}`);
    body.splice(filled, 0, ...fill); body.push(...read(), ...read());
  }
  // the outputs
  if (stage === 'ps') { body.push(`mov${sat()} o0.xyzw, r${int(0, 3)}.xyzw`, `${chance(0.3) ? 'mov o1.xyzw, r4.xyzw' : `add o1.xyzw, r${int(0, 3)}.xyzw, ${src()}`}`); }
  else {
    body.push(`mov o0.xyzw, r${int(0, 3)}.xyzw`);
    if (indexRange) { body.push('and r5.w, r4.x, l(1)', `mov o[r5.w + 1].xyzw, r${int(0, 3)}.xyzw`, `mov o1.xyzw, r${int(0, 3)}.xyzw`, `mov o2.xyzw, r${int(0, 3)}.xyzw`, 'and r5.w, r4.y, l(1)', `mov o[r5.w + 1].xyzw, r4.xyzw`); }
    else body.push(`mov o1.xyzw, r${int(0, 3)}.xyzw`, `mov o2.xyzw, r4.xyzw`);
  }
  body.push('ret');
  const text = [`${stage}_${sm5 ? '5_0' : '4_0'}`, ...sig, ...decls, ...body.flatMap((l) => l.split('\n'))].join('\n') + '\n';
  return { text, stage };
}
