// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Gabriel Perez <gabriel@garox.org>
// The desktop's page on this computer: node serve.mjs SITE [PORT]. The page needs cross-origin isolation, and reads the
// disk image by ranges.
import { createReadStream, statSync } from "node:fs";
import { createServer } from "node:http";
import path from "node:path";
const [site, port = "8766"] = process.argv.slice(2), root = path.resolve(site);
const TYPES = { ".html": "text/html; charset=utf-8", ".js": "text/javascript", ".css": "text/css", ".json": "application/json", ".wasm": "application/wasm", ".ttf": "font/ttf" };
createServer((req, res) => {
	let p, st;
	try { p = path.join(root, path.normalize(decodeURIComponent(new URL(req.url, "http://x").pathname)).replace(/\/$/, "/index.html")); st = statSync(p); if (!st.isFile() || !p.startsWith(root + path.sep)) throw 0; } catch { res.writeHead(404).end(); return; }
	const h = { "content-type": TYPES[path.extname(p)] ?? "application/octet-stream", "cross-origin-opener-policy": "same-origin", "cross-origin-embedder-policy": "require-corp", "cross-origin-resource-policy": "same-origin", "accept-ranges": "bytes", etag: `"${st.size}-${Math.round(st.mtimeMs)}"`, "cache-control": "no-cache" };
	const m = /^bytes=(\d+)-(\d*)$/.exec(req.headers.range ?? "");
	const start = m ? Number(m[1]) : 0, end = m && m[2] ? Math.min(Number(m[2]), st.size - 1) : st.size - 1;
	if (m && (start >= st.size || end < start)) { res.writeHead(416, { "content-range": `bytes */${st.size}` }).end(); return; }
	if (!m && req.headers["if-none-match"] === h.etag) { res.writeHead(304, h).end(); return; }
	res.writeHead(m ? 206 : 200, { ...h, "content-length": end - start + 1, ...(m ? { "content-range": `bytes ${start}-${end}/${st.size}` } : {}) });
	if (req.method === "HEAD" || !st.size) { res.end(); return; }
	createReadStream(p, { start, end }).pipe(res);
}).listen(Number(port), "127.0.0.1", () => console.log(`http://127.0.0.1:${port}/`));
