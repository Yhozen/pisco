// SPDX-License-Identifier: GPL-2.0-or-later
// node tools/dxbc-wgsl/webgpu-check.mjs <shaders dir> [--run <digest> <expected>]: the WGSL tools/shader-prep.mjs
// wrote, compiled by Chrome's WebGPU (headless, SwiftShader) into pipelines: each compute shader alone, each vertex
// shader with its vertex buffers, each pixel shader behind a vertex shader that writes its inputs. With --run, the
// compute shader of fixtures/dxbc/cs_ops.hlsl (by its digest) is dispatched with the inputs its header names and its
// Out buffer compared with <expected> (what Direct3D 11 under Wine wrote, one word a line in hex).
// A SPIR-V module's translation (its JSON says spirv) is built at its JSON's entry point, with its spec constants and
// pisco_ysign given as overrides, its vertex inputs and fragment outputs read from its WGSL; and a bind group is made
// for each group from its JSON's resources alone, which fails when they are not exactly what the pipeline's 'auto'
// layout has (what the back end makes from them).
// Environment: CHROME (default google-chrome).
import { spawn } from 'node:child_process'; import http from 'node:http'; import fs from 'node:fs'; import path from 'node:path'; import os from 'node:os';
const argv = process.argv.slice(2), dir = path.resolve(argv[0] || ''), ri = argv.indexOf('--run');
const run = ri > 0 ? { digest: argv[ri + 1], expected: fs.readFileSync(argv[ri + 2], 'utf8').trim().split('\n').map((l) => ({ v: parseInt(l, 16) >>> 0, near: l.includes('~') })) } : null;
const asF = (u) => new Float32Array(new Uint32Array([u]).buffer)[0];
const same = (got, e) => got === e.v || (e.near && Math.abs(asF(got) - asF(e.v)) <= Math.max(1, Math.abs(asF(e.v))) / 1024);
if (!argv[0] || !fs.existsSync(dir)) { console.error('usage: webgpu-check.mjs <shaders dir> [--run <digest> <expected>]'); process.exit(2); }
const names = fs.readdirSync(dir).filter((f) => f.endsWith('.wgsl')).map((f) => f.slice(0, -5)).sort();

// the page's side
const page = String.raw`<!doctype html><script>
const fmt = { 'f32': 'float32x4', 'u32': 'uint32x4', 'i32': 'sint32x4' }, target = { 'f32': 'rgba32float', 'u32': 'rgba32uint', 'i32': 'rgba32sint' };
async function device() {
  const a = await navigator.gpu.requestAdapter(); if (!a) throw new Error('no WebGPU adapter');
  const requiredFeatures = ['float32-filterable', 'clip-distances', 'shader-f16'].filter((f) => a.features.has(f)), requiredLimits = {};
  for (const k of ['maxStorageBuffersPerShaderStage', 'maxSampledTexturesPerShaderStage', 'maxInterStageShaderVariables', 'maxBindingsPerBindGroup', 'maxStorageTexturesPerShaderStage', 'maxComputeWorkgroupStorageSize', 'maxComputeInvocationsPerWorkgroup', 'maxComputeWorkgroupSizeX', 'maxComputeWorkgroupSizeY', 'maxComputeWorkgroupSizeZ', 'maxColorAttachmentBytesPerSample']) if (k in a.limits) requiredLimits[k] = a.limits[k];
  return a.requestDevice({ requiredFeatures, requiredLimits });
}
const struct = (code, name) => { const m = new RegExp('struct ' + name + ' \\{([^}]*)\\}').exec(code); return m ? m[1].split(',\n').map((s) => s.trim()).filter(Boolean) : []; };
async function pipeline(dev, code, info) {
  if (info.spirv) return spirvPipeline(dev, code, info);
  const module = dev.createShaderModule({ code });
  const errors = (await module.getCompilationInfo()).messages.filter((m) => m.type === 'error').map((m) => m.lineNum + ': ' + m.message);
  if (errors.length) return errors.join(' | ');
  dev.pushErrorScope('validation');
  try {
    if (info.stage === 'compute') await dev.createComputePipelineAsync({ layout: 'auto', compute: { module, entryPoint: 'main' } });
    else if (info.stage === 'vertex') {
      const buffers = struct(code, 'VsIn').map((l) => /@location\((\d+)\) \w+: vec4<(\w+)>/.exec(l)).filter(Boolean).map((m) => ({ arrayStride: 16, attributes: [{ shaderLocation: +m[1], offset: 0, format: fmt[m[2]] }] }));
      await dev.createRenderPipelineAsync({ layout: 'auto', vertex: { module, entryPoint: 'main', buffers }, depthStencil: { format: 'depth32float', depthWriteEnabled: true, depthCompare: 'always' } });
    } else {
      const ins = struct(code, 'PsIn').filter((l) => l.startsWith('@location'));
      const vs = dev.createShaderModule({ code: 'struct O { @builtin(position) p: vec4<f32>, ' + ins.join(', ') + (ins.length ? ',' : '') + ' }\n@vertex fn main() -> O { var o: O; o.p = vec4<f32>(0.0); return o; }' });
      const targets = []; let depth = false;
      for (const l of struct(code, 'PsOut')) { const m = /@location\((\d+)\) \w+: vec4<(\w+)>/.exec(l); if (m) targets[+m[1]] = { format: target[m[2]] }; if (l.includes('frag_depth')) depth = true; }
      for (let i = 0; i < targets.length; i++) targets[i] ??= null;
      const d = { layout: 'auto', vertex: { module: vs, entryPoint: 'main' }, fragment: { module, entryPoint: 'main', targets } };
      if (depth || !targets.length) d.depthStencil = { format: 'depth32float', depthWriteEnabled: true, depthCompare: 'always' };
      await dev.createRenderPipelineAsync(d);
    }
  } catch (e) { dev.popErrorScope(); return e.message; }
  const e = await dev.popErrorScope(); return e ? e.message : null;
}
// ---- SPIR-V translations ----
const VFMT = { f32: 'float32', i32: 'sint32', u32: 'uint32' }, TFMT = { f32: 'rgba32float', i32: 'rgba32sint', u32: 'rgba32uint' };
const vertexFormat = (t) => { const m = /^(?:vec(\d)<)?(f32|i32|u32)>?$/.exec(t); return m && VFMT[m[2]] + (m[1] ? 'x' + m[1] : ''); };
const scalarOf = (t) => /(f32|i32|u32)/.exec(t)?.[1];
const fnOf = (code, name) => {
  const at = code.search(new RegExp('fn ' + name + '\\(')); if (at < 0) return null;
  let i = code.indexOf('(', at), depth = 0, k = i;
  for (; k < code.length; k++) { if (code[k] === '(') depth++; else if (code[k] === ')' && --depth === 0) break; }
  const rest = code.slice(k + 1, code.indexOf('{', k)), arrow = rest.indexOf('->');
  return { params: code.slice(i + 1, k), ret: arrow < 0 ? '' : rest.slice(arrow + 2).trim() };
};
const locations = (text) => [...text.matchAll(/@location\((\d+)\)((?:\s*@interpolate\([^)]*\))?)\s+(?:(\w+)\s*:\s*)?([\w<>]+)/g)].map((m) => ({ loc: +m[1], interp: m[2], type: m[4] }));
const specValue = (s) => s.type === 'f32' || s.type === 'f16' ? new Float32Array(new Uint32Array([s.bits]).buffer)[0] : s.type === 'i32' ? s.bits | 0 : s.type === 'bool' ? (s.bits ? 1 : 0) : s.bits >>> 0;
async function spirvPipeline(dev, code, info) {
  const module = dev.createShaderModule({ code });
  const errors = (await module.getCompilationInfo()).messages.filter((m) => m.type === 'error').map((m) => m.lineNum + ': ' + m.message);
  if (errors.length) return errors.join(' | ');
  const constants = Object.fromEntries((info.specs || []).map((s) => [String(s.id), specValue(s)]));
  if (info.ysign) constants[info.ysign] = 1;
  const stage = { module, entryPoint: info.entry, constants }, f = fnOf(code, info.entry);
  if (!f) return 'no entry point ' + info.entry + ' in the WGSL';
  dev.pushErrorScope('validation');
  let p;
  try {
    if (info.stage === 'compute') p = await dev.createComputePipelineAsync({ layout: 'auto', compute: stage });
    else if (info.stage === 'vertex') {
      const buffers = locations(f.params).map((l) => ({ arrayStride: 16, attributes: [{ shaderLocation: l.loc, offset: 0, format: vertexFormat(l.type) }] }));
      if (buffers.some((b) => !b.attributes[0].format)) return 'a vertex input of a type no vertex format reads: ' + f.params;
      if (buffers.length !== info.inputs.length || buffers.some((b) => !info.inputs.some((i) => i.location === b.attributes[0].shaderLocation))) return 'the JSON inputs are not the WGSL ones';
      p = await dev.createRenderPipelineAsync({ layout: 'auto', vertex: { ...stage, buffers }, depthStencil: { format: 'depth32float', depthWriteEnabled: true, depthCompare: 'always' } });
    } else {
      const ins = locations(f.params);
      const vs = dev.createShaderModule({ code: 'struct O { @builtin(position) p: vec4<f32>, ' + ins.map((l) => '@location(' + l.loc + ')' + l.interp + ' v' + l.loc + ': ' + l.type + ',').join(' ') + ' }\n@vertex fn main() -> O { var o: O; return o; }' });
      const outs = /^@location/.test(f.ret) ? locations(f.ret) : locations(struct(code, f.ret).join(',\n'));
      const targets = []; for (const o of outs) targets[o.loc] = { format: TFMT[scalarOf(o.type)] };
      for (let i = 0; i < targets.length; i++) targets[i] ??= null;
      const d = { layout: 'auto', vertex: { module: vs, entryPoint: 'main' }, fragment: { ...stage, targets } };
      if (!targets.length || /frag_depth/.test(f.ret + struct(code, f.ret).join())) d.depthStencil = { format: 'depth32float', depthWriteEnabled: true, depthCompare: 'always' };
      p = await dev.createRenderPipelineAsync(d);
    }
  } catch (e) { dev.popErrorScope(); return e.message; }
  let e = await dev.popErrorScope(); if (e) return e.message;
  // the JSON's resources, one made for each by its WGSL type, bound in groups through the pipeline's own layouts
  const types = {};
  for (const m of code.matchAll(/@group\((\d+)\) @binding\((\d+)\)\s*var(<[^>]*>)?\s+\w+\s*:\s*([^;]+);/g)) types[m[1] + '/' + m[2]] = [m[3] || '', m[4].trim()];
  const groups = {};
  dev.pushErrorScope('validation');
  for (const r of info.resources) {
    const [space, type] = types[r.group + '/' + r.binding] || ['', ''];
    let res;
    if (space.startsWith('<uniform')) res = { buffer: dev.createBuffer({ size: 65536, usage: GPUBufferUsage.UNIFORM }) };
    else if (space.startsWith('<storage')) res = { buffer: dev.createBuffer({ size: 65536, usage: GPUBufferUsage.STORAGE }) };
    else if (type.startsWith('sampler')) res = dev.createSampler(type === 'sampler_comparison' ? { compare: 'less' } : {});
    else if (type.startsWith('texture_storage_')) {
      const m = /texture_storage_(\w+)<(\w+),/.exec(type), dim = m[1].replace('_array', '');
      res = dev.createTexture({ size: [4, dim === '1d' ? 1 : 4, m[1].includes('array') || dim === '3d' ? 2 : 1], format: m[2], dimension: dim, usage: GPUTextureUsage.STORAGE_BINDING }).createView({ dimension: m[1].replace('_', '-') });
    } else if (type.startsWith('texture_')) {
      const m = /texture_(depth_)?(multisampled_)?(1d|2d_array|2d|3d|cube_array|cube)(?:<(\w+)>)?/.exec(type), cube = m[3].startsWith('cube');
      const format = m[1] ? 'depth32float' : { i32: 'rgba8sint', u32: 'rgba8uint' }[m[4]] || 'rgba8unorm';
      res = dev.createTexture({ size: [4, m[3] === '1d' ? 1 : 4, cube ? (m[3] === 'cube' ? 6 : 12) : m[3] === '2d_array' || m[3] === '3d' ? 2 : 1], format, sampleCount: m[2] ? 4 : 1,
        dimension: m[3] === '1d' ? '1d' : m[3] === '3d' ? '3d' : '2d', usage: GPUTextureUsage.TEXTURE_BINDING | (m[2] ? GPUTextureUsage.RENDER_ATTACHMENT : 0) }).createView({ dimension: m[3].replace('_', '-') });
    } else { dev.popErrorScope(); return 'resource ' + r.group + '/' + r.binding + ' of the JSON is not in the WGSL'; }
    (groups[r.group] ??= []).push({ binding: r.binding, resource: res });
  }
  for (const g of Object.keys(groups)) dev.createBindGroup({ layout: p.getBindGroupLayout(+g), entries: groups[g] });
  e = await dev.popErrorScope(); return e ? 'bind groups from the JSON: ' + e.message : null;
}
async function check(names) {
  const dev = await device(), out = {};
  for (const n of names) {
    const [code, info] = await Promise.all([fetch(n + '.wgsl').then((r) => r.text()), fetch(n + '.json').then((r) => r.json())]);
    out[n] = { stage: info.stage, error: await pipeline(dev, code, info) };
  }
  return out;
}
// fixtures/dxbc/cs_ops.hlsl: its inputs, as tools/dxbc-wgsl/csrun.c gives them to Direct3D 11
async function runOps(n) {
  const dev = await device(), f32 = (x) => new Uint32Array(new Float32Array([x]).buffer)[0];
  const [code, info] = await Promise.all([fetch(n + '.wgsl').then((r) => r.text()), fetch(n + '.json').then((r) => r.json())]);
  const module = dev.createShaderModule({ code }), p = await dev.createComputePipelineAsync({ layout: 'auto', compute: { module, entryPoint: 'main' } });
  const buf = (words, usage) => { const b = dev.createBuffer({ size: words.length * 4, usage: usage | GPUBufferUsage.COPY_DST | GPUBufferUsage.COPY_SRC }); dev.queue.writeBuffer(b, 0, new Uint32Array(words)); return b; };
  const In = buf([f32(1.5), 7, f32(-7), 0x80000000, 0x12345678, 3, f32(3.14159265), 0x7f800000, f32(-2.5), 0xffffffff, 33, 0xf0, f32(0.3), 0x3c00, f32(2), 0x7fc00000], GPUBufferUsage.STORAGE);
  const K = buf([0, 1, 2, 3, f32(0.25), f32(0.5), f32(0.75), f32(1)], GPUBufferUsage.UNIFORM);
  const Out = buf(new Array(256).fill(0), GPUBufferUsage.STORAGE), Raw = buf(new Array(64).fill(0), GPUBufferUsage.STORAGE);
  const filterable = dev.features.has('float32-filterable'), T = dev.createTexture({ size: [4, 4, 2], format: filterable ? 'rgba32float' : 'rgba16float', usage: GPUTextureUsage.TEXTURE_BINDING | GPUTextureUsage.COPY_DST });
  const tx = filterable ? new Float32Array(2 * 16 * 4) : new Uint16Array(2 * 16 * 4), h = (x) => [0, 0x3c00, 0x4000, 0x4200][x];
  for (let l = 0; l < 2; l++) for (let y = 0; y < 4; y++) for (let x = 0; x < 4; x++) tx.set(filterable ? [x, y, l, 1] : [h(x), h(y), h(l), h(1)], ((l * 4 + y) * 4 + x) * 4);
  dev.queue.writeTexture({ texture: T }, tx, { bytesPerRow: 4 * tx.BYTES_PER_ELEMENT * 4, rowsPerImage: 4 }, [4, 4, 2]);
  const S = dev.createSampler({ magFilter: 'nearest', minFilter: 'nearest', addressModeU: 'clamp-to-edge', addressModeV: 'clamp-to-edge' });
  const by = { 'cbv/0': { buffer: K }, 'srv/0': { buffer: In }, 'srv/1': T.createView({ dimension: '2d-array' }), 'sampler/0': S, 'uav/0': { buffer: Out }, 'uav/1': { buffer: Raw } };
  const groups = {};
  for (const r of info.resources) (groups[r.group] ??= []).push({ binding: r.binding, resource: by[r.kind + '/' + r.register] });
  const enc = dev.createCommandEncoder(), pass = enc.beginComputePass(); pass.setPipeline(p);
  for (const g of Object.keys(groups)) pass.setBindGroup(+g, dev.createBindGroup({ layout: p.getBindGroupLayout(+g), entries: groups[g] }));
  pass.dispatchWorkgroups(1); pass.end();
  const read = dev.createBuffer({ size: 1024, usage: GPUBufferUsage.MAP_READ | GPUBufferUsage.COPY_DST });
  enc.copyBufferToBuffer(Out, 0, read, 0, 1024); dev.queue.submit([enc.finish()]);
  await read.mapAsync(GPUMapMode.READ); return Array.from(new Uint32Array(read.getMappedRange()));
}
</script>`;

// a server for the page and the shaders, Chrome, and the DevTools protocol
const server = http.createServer((q, s) => {
  const f = decodeURIComponent(new URL(q.url, 'http://x').pathname.slice(1));
  if (!f || f === 'index.html') { s.writeHead(200, { 'content-type': 'text/html' }); s.end(page); return; }
  const p = path.join(dir, path.basename(f));
  if (!fs.existsSync(p)) { s.writeHead(404); s.end(); return; }
  s.writeHead(200, { 'content-type': f.endsWith('.json') ? 'application/json' : 'text/plain' }); s.end(fs.readFileSync(p));
});
await new Promise((r) => server.listen(0, '127.0.0.1', r));
const port = server.address().port, dbg = 9300 + Math.floor(Math.random() * 500), profile = fs.mkdtempSync(path.join(os.tmpdir(), 'webgpu-check-'));
const chrome = spawn(process.env.CHROME || 'google-chrome', ['--headless=new', `--remote-debugging-port=${dbg}`, `--user-data-dir=${profile}`, '--no-first-run', '--no-sandbox',
  '--enable-unsafe-webgpu', '--enable-features=Vulkan', '--use-vulkan=swiftshader', '--use-webgpu-adapter=swiftshader', '--enable-unsafe-swiftshader', '--use-angle=swiftshader', '--use-gl=angle', 'about:blank'], { stdio: 'ignore' });
const end = (code) => { chrome.on('exit', () => { try { fs.rmSync(profile, { recursive: true, force: true }); } catch {} process.exit(code); }); chrome.kill(); server.close(); setTimeout(() => process.exit(code), 3000); };
let target;
for (let i = 0; i < 100 && !target; i++) { await new Promise((r) => setTimeout(r, 200)); try { target = (await (await fetch(`http://127.0.0.1:${dbg}/json/list`)).json()).find((t) => t.type === 'page'); } catch {} }
if (!target) { console.log('Chrome did not start'); end(1); }
const ws = new WebSocket(target.webSocketDebuggerUrl); await new Promise((r) => ws.addEventListener('open', r));
let id = 0; const waiting = new Map();
ws.addEventListener('message', (m) => { const d = JSON.parse(m.data); if (d.id && waiting.has(d.id)) { waiting.get(d.id)(d); waiting.delete(d.id); } });
const send = (method, params) => new Promise((r) => { const i = ++id; waiting.set(i, r); ws.send(JSON.stringify({ id: i, method, params })); });
const evaluate = async (expression) => { const r = await send('Runtime.evaluate', { expression, awaitPromise: true, returnByValue: true }); if (r.result.exceptionDetails) throw new Error(r.result.exceptionDetails.exception?.description || r.result.exceptionDetails.text); return r.result.result.value; };
await send('Page.navigate', { url: `http://127.0.0.1:${port}/index.html` });
for (let i = 0; i < 50; i++) { await new Promise((r) => setTimeout(r, 100)); if (await evaluate('typeof check === "function"').catch(() => false)) break; }

let bad = 0;
const res = await evaluate(`check(${JSON.stringify(names)})`);
// a limit of this adapter's (SwiftShader: 16 sampled textures a stage, 256 invocations a workgroup) is not the shader's fault
const by = {}, limits = {};
for (const [n, r] of Object.entries(res)) {
  by[r.stage] ??= [0, 0]; by[r.stage][0]++;
  if (!r.error) continue;
  const m = /The (number of [\w ]+|total number of workgroup invocations) \((\d+)\)[^(]*\((\d+)\)/.exec(r.error);
  if (m) { const k = `${m[1]} ${m[2]} > ${m[3]}`; limits[k] = (limits[k] || 0) + 1; continue; }
  bad++; by[r.stage][1]++; if (bad <= +(process.env.SHOW || 5)) console.log(`${n} (${r.stage}): ${r.error.slice(0, 400)}`);
}
const nl = Object.values(limits).reduce((a, b) => a + b, 0);
console.log(`webgpu: ${names.length} shaders, ${names.length - bad - nl} make pipelines in Chrome (${Object.entries(by).map(([s, [n, b]]) => `${s} ${n - b} of ${n}`).join(', ')})${nl ? `; ${nl} over the adapter's limits: ${Object.entries(limits).map(([k, v]) => `${v} with ${k}`).join(', ')}` : ''}${bad ? `; ${bad} refused` : ''}`);
if (run) {
  const got = await evaluate(`runOps(${JSON.stringify(run.digest)})`), diff = [];
  for (let i = 0; i < run.expected.length; i++) if (!same(got[i] >>> 0, run.expected[i])) diff.push(`Out[${i}] ${got[i].toString(16)}, Direct3D ${run.expected[i].v.toString(16)}`);
  console.log(diff.length ? `cs_ops: ${diff.length} words differ from Direct3D 11's: ${diff.slice(0, 8).join('; ')}` : `cs_ops: its ${run.expected.length} words are Direct3D 11's`);
  if (diff.length) bad++;
}
end(bad ? 1 : 0);
