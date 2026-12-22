// SPDX-License-Identifier: GPL-2.0-or-later
// A compute shader's thread group: Direct3D 11's largest is 1,024 threads (1024 x 1024 x 64 at most) with 32 KiB of
// memory of their own, WebGPU's defaults are 256 (256 x 256 x 64) with 16 KiB. A device is asked for Direct3D's, or
// for what the adapter has where that is less (docs/spec/shaders.md). Pure: tests/pipelines.mjs checks it without a GPU.
export const COMPUTE_LIMITS = { maxComputeWorkgroupSizeX: 1024, maxComputeWorkgroupSizeY: 1024, maxComputeWorkgroupSizeZ: 64, maxComputeInvocationsPerWorkgroup: 1024, maxComputeWorkgroupStorageSize: 32768 };

// what to ask of an adapter with these limits (one it does not name is left out)
export const computeLimits = (has) => Object.fromEntries(Object.entries(COMPUTE_LIMITS).filter(([k]) => has[k] !== undefined).map(([k, v]) => [k, Math.min(v, has[k])]));

// the limits of a device a compute shader is over, in words ('' when none). group: its threads in x, y and z; code:
// its WGSL, for the group's memory of a DXBC translation (each variable in whole 16 bytes, as WebGPU counts it)
export function overComputeLimits(limits, group, code) {
  const [x, y, z] = group ?? [0, 0, 0]; let bytes = 0;
  for (const m of (code ?? '').matchAll(/^var<workgroup> \w+: (?:array<(?:atomic<u32>|u32), (\d+)>|u32);/gm)) bytes += Math.ceil(4 * (m[1] ?? 1) / 16) * 16;
  const over = [['X', x], ['Y', y], ['Z', z]].map(([a, n]) => [`maxComputeWorkgroupSize${a}`, n]);
  over.push(['maxComputeInvocationsPerWorkgroup', x * y * z], ['maxComputeWorkgroupStorageSize', bytes]);
  return over.filter(([k, n]) => n > limits[k]).map(([k, n]) => `${k} is ${limits[k]} here, it needs ${n}`).join(', ');
}
