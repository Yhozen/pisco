// SPDX-License-Identifier: GPL-2.0-or-later
// A GPU capture's folder (capture.js), on this machine: only inside the repository's out/, which git leaves out, as a
// capture holds the app's data. Node's host writes it here; the page's goes through tools/serve.mjs (--gpu-capture).
import fs from 'node:fs'; import path from 'node:path';

export const outDir = path.resolve(path.dirname(new URL(import.meta.url).pathname), '../../out');
// the folder SW_GPU_CAPTURE names, made absolute; an error when it is not inside out/
export function captureFolder(p) {
  const d = path.resolve(p), rel = path.relative(outDir, d);
  if (!rel || rel.startsWith('..') || path.isAbsolute(rel)) throw new Error(`SW_GPU_CAPTURE: ${p} is not inside out/ (a capture holds the app's data: it stays in out/, which git leaves out)`);
  return d;
}
// capture.js's sink, as files: gpu.cap (written 4 MiB at a time) and capture.json at the end
export function fileSink(dir) {
  fs.mkdirSync(dir, { recursive: true });
  const fd = fs.openSync(path.join(dir, 'gpu.cap'), 'w');
  let parts = [], size = 0;
  const flush = () => { if (size) fs.writeSync(fd, Buffer.concat(parts, size)); parts = []; size = 0; };
  return {
    write(b) { parts.push(b); size += b.length; if (size >= 4 << 20) flush(); },
    end(meta) { flush(); fs.closeSync(fd); fs.writeFileSync(path.join(dir, 'capture.json'), JSON.stringify(meta, null, 1) + '\n'); },
  };
}
