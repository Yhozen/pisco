// SPDX-License-Identifier: GPL-2.0-or-later
// The WebGPU device the page's back end draws with (main.js; replay.js the same): the features it can use where the
// adapter has them, and as many bindings a stage as the adapter has (a Direct3D 11 shader may use 128 textures and 16
// samplers, and WebGPU's defaults, 16 sampled textures a stage, are below what Asteroids' shaders use: 17), and as many
// layers of a texture (Direct3D 11 gives 2,048, WebGPU's default is 256; Rise of the Tomb Raider's reflections are 1,020), and as wide
// a texture (Direct3D 11 gives 16,384, WebGPU's default is 8,192), and a compute shader's
// thread group up to Direct3D 11's largest (../gpu/compute-limits.js), and as large a buffer (WebGPU's default is 256 MiB, 128 of them
// bound to a shader; Metro Exodus's vertex pool is 465).
// without: features left out (the page's without=)
import { computeLimits } from '../gpu/compute-limits.js';
export const WANT = ['texture-compression-bc', 'texture-compression-bc-sliced-3d', 'rg11b10ufloat-renderable', 'float32-filterable', 'float32-blendable', 'depth32float-stencil8', 'bgra8unorm-storage', 'indirect-first-instance', 'texture-formats-tier1', 'texture-formats-tier2', 'texture-component-swizzle', 'clip-distances', 'depth-clip-control', 'timestamp-query', 'subgroups', 'atomic-vec2u-min-max'];
export async function openDevice(adapter, without = []) {
  const want = WANT.filter((f) => adapter.features.has(f) && !without.includes(f)), limits = computeLimits(adapter.limits);
  // (16-bit floats are used only together with 16-bit integers, which no browser has: the native host does)
  if (adapter.features.has('wgpu-shader-i16') && adapter.features.has('shader-f16') && !without.includes('shader-f16')) want.push('shader-f16');
  for (const k of ['maxBufferSize', 'maxStorageBufferBindingSize', 'maxSampledTexturesPerShaderStage', 'maxSamplersPerShaderStage', 'maxStorageBuffersPerShaderStage', 'maxStorageTexturesPerShaderStage', 'maxUniformBuffersPerShaderStage', 'maxBindingsPerBindGroup', 'maxDynamicUniformBuffersPerPipelineLayout', 'maxDynamicStorageBuffersPerPipelineLayout', 'maxTextureArrayLayers', 'maxTextureDimension1D', 'maxTextureDimension2D', 'maxTextureDimension3D', 'maxColorAttachmentBytesPerSample', 'maxInterStageShaderVariables', 'maxVertexAttributes']) if (adapter.limits[k] !== undefined) limits[k] = adapter.limits[k];
  const device = await adapter.requestDevice({ requiredFeatures: want, requiredLimits: limits }), { subgroupMinSize: least, subgroupMaxSize: most } = adapter.info ?? {};
  device.answersDue = 96;   // (after a frame of more than 16 lists, backend.js: one of Unreal Engine's is some 70, and with 16 the page stood still for them)
  if (want.includes('subgroups') && least && most) device.waves = [least, most];   // (as the native host's device says it)
  return { device, features: want };
}
