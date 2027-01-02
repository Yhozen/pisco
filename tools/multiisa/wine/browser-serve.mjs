// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Gabriel Perez <gabriel@garox.org>
import http from "node:http"; import fs from "node:fs";
const files = { "/": ["index.html", "text/html"], "/main.js": ["main.js", "text/javascript"], "/unkernel.wasm": [process.argv[2], "application/wasm"], "/disk.ext4": [process.argv[3], "application/octet-stream"] };
http.createServer((q, r) => {
  const f = files[q.url.split("?")[0]]; if (!f) { r.writeHead(404); return r.end(); }
  if (f[0].endsWith("ext4")) { const r0 = q.headers.range; globalThis.n = (globalThis.n ?? 0) + 1; if (globalThis.n < 6 || globalThis.n % 500 === 0) console.log(globalThis.n, q.method, r0 ?? "whole"); }
  const size = fs.statSync(f[0]).size, h = { "Content-Type": f[1], "Accept-Ranges": "bytes", "Cross-Origin-Opener-Policy": "same-origin", "Cross-Origin-Embedder-Policy": "require-corp" };
  const m = /bytes=(\d+)-(\d*)/.exec(q.headers.range ?? "");
  const a = m ? +m[1] : 0, b = m && m[2] ? Math.min(+m[2], size - 1) : size - 1;
  if (m) h["Content-Range"] = `bytes ${a}-${b}/${size}`;
  h["Content-Length"] = b - a + 1; r.writeHead(m ? 206 : 200, h);
  if (q.method === "HEAD") return r.end(); fs.createReadStream(f[0], { start: a, end: b }).pipe(r);
}).listen(8777, "127.0.0.1", () => console.log("serving"));
