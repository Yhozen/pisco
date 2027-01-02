// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Gabriel Perez <gabriel@garox.org>
import { createKernel } from "../js/web.ts";
const text = new TextDecoder(); let buf = "", line = "", shot = null; const t0 = performance.now();
const say = (s) => console.log(`[${((performance.now() - t0) / 1000).toFixed(1)} s] ${s}`);
async function draw(b64, n) {
  const gz = Uint8Array.from(atob(b64), (c) => c.charCodeAt(0));
  const d = new DataView(await new Response(new Blob([gz]).stream().pipeThrough(new DecompressionStream("gzip"))).arrayBuffer());
  const h = (i) => d.getUint32(i * 4), w = h(4), ht = h(5), bpl = h(12), off = h(0) + h(19) * 12;
  const cv = document.querySelector("canvas"); cv.width = w; cv.height = ht; const g = cv.getContext("2d"), im = g.createImageData(w, ht);
  for (let y = 0; y < ht; y++) for (let x = 0; x < w; x++) { const s = off + y * bpl + x * 4, t = (y * w + x) * 4; im.data[t] = d.getUint8(s + 2); im.data[t + 1] = d.getUint8(s + 1); im.data[t + 2] = d.getUint8(s); im.data[t + 3] = 255; }
  g.putImageData(im, 0, 0); say(`screenshot ${n} drawn ${w}x${ht}`);
}
const vm = await createKernel({ kernel: "/unkernel.wasm", distro: "/disk.ext4", memoryMiB: 3072, cmdline: "console=hvc0 root=/dev/wda rw init=/bin/sh" });
say("kernel started"); let bytesSeen = 0; vm.onOutput((b) => { bytesSeen += b.length; }); setInterval(() => say(`console ${bytesSeen} bytes; tail: ${JSON.stringify(buf.slice(-80))}; line: ${line.slice(0, 120)}`), 15000);
let typed = false, n = 0;
vm.onOutput((bytes) => {
  buf += text.decode(bytes, { stream: true });
  let i; while ((i = buf.indexOf("\n")) >= 0) {
    line = buf.slice(0, i).replace(/\r|\x1b\[[?0-9;]*[a-z]/g, ""); buf = buf.slice(i + 1);
    if (line === "SHOT_BEGIN") shot = "";
    else if (line === "SHOT_END") { draw(shot, ++n); shot = null; }
    else if (shot !== null) shot += line;
    else if (/^== |GUEST|panic|rror|VFS|wda|EXT4|Run \/bin/.test(line)) say(line.slice(0, 150));
  }
  if (!typed && buf.includes("~ #")) { typed = true; vm.write("mkdir -p /l /u /o; mount -o ro /dev/wda /l; mount -t tmpfs u /u; mkdir /u/up /u/wk; mount -t overlay o -o lowerdir=/l,upperdir=/u/up,workdir=/u/wk /o; mount -t proc proc /o/proc; mount -t devtmpfs dev /o/dev; mkdir -p /o/dev/shm /o/dev/pts; mount -t tmpfs shm /o/dev/shm; mount -t tmpfs tmp /o/tmp; chroot /o /bin/busybox sh /root/browser.sh\n"); }
});
vm.exited.then((e) => say(`exited ${e.kind} ${e.code}`), (e) => say(`error ${e}`));
