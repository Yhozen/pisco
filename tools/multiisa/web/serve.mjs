// SPDX-License-Identifier: GPL-2.0-or-later
// Static server for the demo page (cross-origin isolated, no caching).
//   node serve.mjs <site-dir> [port]
import { createServer } from "node:http";
import { readFile, stat } from "node:fs/promises";
import path from "node:path";
const [dir, port = "8765"] = process.argv.slice(2);
const types = { ".html": "text/html", ".js": "text/javascript", ".mjs": "text/javascript", ".css": "text/css", ".wasm": "application/wasm", ".json": "application/json" };
createServer(async (req, res) => {
	try {
		// (in the try: a malformed URL, `/%`, is a 404, not the server's end)
		const p = path.join(dir, path.normalize(decodeURIComponent(new URL(req.url, "http://x").pathname)).replace(/^\/+/, "") || "index.html");
		const f = (await stat(p)).isDirectory() ? path.join(p, "index.html") : p;
		const body = await readFile(f);
		res.writeHead(200, { "content-type": types[path.extname(f)] ?? "application/octet-stream", "cross-origin-opener-policy": "same-origin", "cross-origin-embedder-policy": "require-corp", "cache-control": "no-store", "content-length": body.byteLength });
		res.end(body);
	} catch { res.writeHead(404); res.end("not found"); }
}).listen(Number(port), "127.0.0.1", () => console.log(`http://127.0.0.1:${port}/`));
