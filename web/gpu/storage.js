// SPDX-License-Identifier: GPL-2.0-or-later
// Render targets a shader may write, without the usage for it until one does.
//
// Metal keeps a texture compressed, which costs an Apple GPU less memory traffic, unless the texture has the usage for a
// shader's writes (STORAGE_BINDING). An app names that for many more targets than its shaders ever write: Unreal Engine 5
// does for all that might be. So a target is made without it. At the first write it is made again with it, and what it holds is
// copied, in the encoder that is open, no pass being. (docs/rendering.md#a-target-no-shader-writes)
//
// An app that makes such a target anew all the time and always writes it would pay for a second texture and a copy each
// time: once FEW targets of one size and format were made and every one was written, the next have the usage at once.
export const FEW = 4;

export function lateStorage(device, on = true) {
  const stats = { on, without: 0, again: 0 }, shapes = new Map();   // (on: may be changed as it runs, for the targets made after)
  const shapeOf = (d) => `${d.format}|${d.dimension}|${d.size.width}x${d.size.height}x${d.size.depthOrArrayLayers}|${d.mipLevelCount}`;
  return {
    stats,
    // a target about to be made: its descriptor (r.made) loses the usage; r.unstored: until it is written
    made(r) {
      if (!stats.on) return;
      const k = shapeOf(r.made); let s = shapes.get(k); if (!s) shapes.set(k, s = { made: 0, written: 0 });
      if (s.made >= FEW && s.written >= s.made) return;
      s.made++; stats.without++; r.shape = s; r.unstored = true; r.made = { ...r.made, usage: r.made.usage & ~GPUTextureUsage.STORAGE_BINDING };
    },
    // a shader writes it: r.gpu is another texture with the same texels; the old one is returned, to be destroyed when this work is done
    written(r, enc) {
      const was = r.gpu, d = r.made = { ...r.made, usage: r.made.usage | GPUTextureUsage.STORAGE_BINDING }, z = d.size;
      r.unstored = false; r.shape.written++; stats.again++; r.gpu = device.createTexture(d); r.views = new Map();
      for (let m = 0; m < d.mipLevelCount; m++) enc.copyTextureToTexture({ texture: was, mipLevel: m }, { texture: r.gpu, mipLevel: m },
        { width: Math.max(1, z.width >> m), height: Math.max(1, z.height >> m), depthOrArrayLayers: d.dimension === '3d' ? Math.max(1, z.depthOrArrayLayers >> m) : z.depthOrArrayLayers });
      return was;
    },
  };
}
