// SPDX-License-Identifier: GPL-2.0-or-later
// What was copied into a buffer of the GPU's from bytes the app wrote, so that they need not be read back (backend.js, wordsAt).
// The instances of a structure for rays are asked for on the processor (rays.js), and an app gives them in such a buffer: wgpu's
// renderers write them into a staging buffer each frame and copy them over. To read them back is to wait for all the GPU was
// given before: Horizon waited 17 of 20 ms a frame on an M1.
// Kept only for a buffer whose bytes were asked for once. `r.gpuWrites` counts every write of the GPU to a buffer (backend.js,
// wrote): a write that is no such copy changes it, and nothing kept is true any more.

// `bytes()`: the n bytes copied to `off`, or null when they are not known. Called once the copy is counted
export function cameFrom(r, off, n, bytes) {
  if (!r.asked) return;
  const k = r.fromApp?.writes === r.gpuWrites - 1 ? r.fromApp : { list: [] }, b = bytes();
  r.fromApp = { writes: b ? r.gpuWrites : -1, list: b ? [...k.list.filter((c) => c.off + c.bytes.length <= off || c.off >= off + n), { off, bytes: b }] : [] };
}
// n bytes at `off` as words of their own; null: to be read back
export function askedFor(r, off, n) {
  r.asked = true; if (!r.fromApp || r.fromApp.writes !== r.gpuWrites) return null;
  const c = r.fromApp.list.find((x) => x.off <= off && off + n <= x.off + x.bytes.length); return c ? new Uint32Array(c.bytes.slice(off - c.off, off - c.off + n).buffer) : null;
}
