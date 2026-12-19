// SPDX-License-Identifier: GPL-2.0-or-later
// An app's memory as its module declares it (docs/memory.md): a wasm32 build imports a 32-bit memory of at most 4 GiB,
// a wasm64 build (tools/build-app.sh with WIDTH=wasm64) a 64-bit one (Memory64) of up to 16 GiB, the JS API's cap.
// Read from the module's import section, as the JS API does not say a memory import's type.

// the limits of the module's env.memory import: { memory64, shared, initial, maximum } in 64 KiB pages, or null
export function memoryImport(bytes) {
  const b = bytes instanceof Uint8Array ? bytes : new Uint8Array(bytes);
  let at = 8;
  const leb = () => { let v = 0n, s = 0n, x; do { x = b[at++]; v |= BigInt(x & 0x7f) << s; s += 7n; } while (x & 0x80); return v; };
  const name = () => { const n = Number(leb()); const s = new TextDecoder().decode(b.subarray(at, at + n)); at += n; return s; };
  const limits = () => { const flags = b[at++]; const initial = leb(); const maximum = flags & 1 ? leb() : null; return { flags, initial, maximum }; };
  while (at < b.length) {
    const id = b[at++]; const size = Number(leb()); const end = at + size;
    if (id !== 2) { at = end; continue; }
    for (let n = Number(leb()); n > 0; n--) {
      const mod = name(), field = name(), kind = b[at++];
      if (kind === 0) leb();
      else if (kind === 1) { at++; limits(); }
      else if (kind === 2) {
        const l = limits();
        if (mod === 'env' && field === 'memory') return { memory64: !!(l.flags & 4), shared: !!(l.flags & 2), initial: l.initial, maximum: l.maximum };
      } else if (kind === 3) at += 2;
      else if (kind === 4) { at++; leb(); }
    }
    return null;
  }
  return null;
}

// the memory to give such a module: wasm32's of 64 MiB at first, or the module's own initial size when that is more
// (`maximum32` pages at most, 4 GiB unless a phone's browser asks for less); wasm64's of the module's own maximum, its pages counted as BigInts as the JS API wants for an i64 memory
export function appMemory(info, maximum32 = 65536) {
  if (info?.memory64) {
    const maximum = info.maximum ?? 262144n;
    return new WebAssembly.Memory({ initial: info.initial > 1024n ? info.initial : 1024n, maximum, shared: true, address: 'i64' });
  }
  // (64 MiB, or what the module declares when that is more: an app whose images end high, tools/build-app.sh)
  return new WebAssembly.Memory({ initial: Math.max(1024, Number(info?.initial ?? 0n)), maximum: maximum32, shared: true });
}

// An image's config says which memory its module wants (docs/spec/image.md: `guest.memory64`); a host gives that one,
// and refuses an image whose module imports another
export function checkMemory(config, info) {
  const want = !!config?.guest?.memory64, has = !!info?.memory64;
  if (want !== has) throw new Error(`image: its config says a ${want ? '64' : '32'}-bit memory, its module imports a ${has ? '64' : '32'}-bit one`);
  return info;
}
