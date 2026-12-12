// SPDX-License-Identifier: GPL-2.0-or-later
// node.mjs <folder with node_modules/webgpu> [dawn flags...]: bench-core.mjs on Dawn's node bindings, Dawn in this
// process. Flags are dawn.node's (backend=vulkan, backend=null, adapter=SwiftShader, enable-dawn-features=...).
import { createRequire } from 'node:module';
import path from 'node:path';
import { pathToFileURL } from 'node:url';
import { runBench } from './bench-core.mjs';
const [dir, ...flags] = process.argv.slice(2);
const { create, globals } = await import(pathToFileURL(createRequire(path.resolve(dir) + '/')
  .resolve('webgpu')).href);
Object.assign(globalThis, globals);
const gpu = create(flags);
const adapter = await gpu.requestAdapter();
if (!adapter) { console.log(JSON.stringify({ error: 'no adapter for ' + flags.join(' ') })); process.exit(1); }
const device = await adapter.requestDevice();
const info = adapter.info ?? {};
const r = await runBench(device, { N: +(process.env.N || 4000), L: +(process.env.L || 40), frames: +(process.env.FRAMES || 14) });
const lim = {}; for (const k of ['maxSampledTexturesPerShaderStage', 'maxBindGroups', 'maxBufferSize', 'maxUniformBufferBindingSize', 'maxTextureDimension2D', 'maxColorAttachments']) lim[k] = adapter.limits[k];
console.log(JSON.stringify({ ...r, adapter: `${info.vendor} ${info.architecture} ${info.device} ${info.description}`.trim(), features: [...adapter.features].sort(), limits: lim }));
process.exit(0);
