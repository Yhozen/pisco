// SPDX-License-Identifier: GPL-2.0-or-later
// chrome.mjs [chrome flags...]: serves this folder, opens page.html in headless Chrome and prints what the page
// posts back (bench-core.mjs's result, one JSON line). GPU=host: the machine's own GPU (a Mac's Metal); otherwise
// SwiftShader, as tools/run-chrome.mjs. CHROME: the browser's binary. N: draws a frame; L: full-screen triangles a
// frame; FRAMES: frames a case.
import http from 'node:http'; import fs from 'node:fs'; import path from 'node:path'; import os from 'node:os';
import { spawn } from 'node:child_process';
const here = path.dirname(new URL(import.meta.url).pathname), extra = process.argv.slice(2);
const types = { '.html': 'text/html', '.mjs': 'text/javascript' };
let chrome;
const server = http.createServer((q, s) => {
  if (q.method === 'POST') { let b = ''; q.on('data', (d) => (b += d)); q.on('end', () => { console.log(b); s.end('ok'); chrome?.kill(); server.close(); setTimeout(() => process.exit(0), 200); }); return; }
  const f = path.join(here, path.basename(new URL(q.url, 'http://x').pathname));
  if (!fs.existsSync(f)) { s.writeHead(404); s.end(); return; }
  s.writeHead(200, { 'content-type': types[path.extname(f)] || 'application/octet-stream', 'cross-origin-opener-policy': 'same-origin', 'cross-origin-embedder-policy': 'require-corp' });
  s.end(fs.readFileSync(f));
});
server.listen(0, '127.0.0.1', () => {
  const port = server.address().port, profile = fs.mkdtempSync(path.join(os.tmpdir(), 'gpucost-'));
  const bin = process.env.CHROME || (process.platform === 'darwin' ? '/Applications/Google Chrome.app/Contents/MacOS/Google Chrome' : 'google-chrome');
  const gpu = process.env.GPU === 'host' ? ['--enable-unsafe-webgpu']
    : ['--enable-unsafe-webgpu', '--enable-features=Vulkan', '--use-vulkan=swiftshader', '--use-webgpu-adapter=swiftshader', '--enable-unsafe-swiftshader', '--use-angle=swiftshader', '--use-gl=angle'];
  const sandbox = process.platform === 'linux' ? ['--no-sandbox'] : [];   // (a container's Chrome has no sandbox to use)
  const page = `http://127.0.0.1:${port}/page.html?n=${process.env.N || 4000}&l=${process.env.L || 40}&frames=${process.env.FRAMES || 14}`;
  chrome = spawn(bin, ['--headless=new', `--user-data-dir=${profile}`, '--no-first-run', ...sandbox, ...gpu, ...extra, page], { stdio: 'ignore' });
  process.on('exit', () => { try { fs.rmSync(profile, { recursive: true, force: true }); } catch {} });
  setTimeout(() => { console.log(JSON.stringify({ error: 'no result in 240 s' })); chrome.kill(); process.exit(1); }, 240000);
});
