// SPDX-License-Identifier: GPL-2.0-or-later
// node tests/wgsl-chrome.mjs <folder>: every .wgsl file of the folder compiled by headless Chrome (createShaderModule).
// naga takes some WGSL that Chrome refuses (`a && b || c` without brackets), so what a page runs is asked of Chrome.
// Prints what is refused and why; exit status 1 then, or when Chrome has no WebGPU. Environment: CHROME.
import { spawn } from 'node:child_process'; import fs from 'node:fs'; import http from 'node:http'; import os from 'node:os'; import path from 'node:path';
const dir = process.argv[2]; if (!dir) { console.error('usage: wgsl-chrome.mjs <folder>'); process.exit(2); }
const code = Object.fromEntries(fs.readdirSync(dir).filter((f) => f.endsWith('.wgsl')).sort().map((f) => [f, fs.readFileSync(path.join(dir, f), 'utf8')]));
const server = http.createServer((q, s) => { s.writeHead(200, { 'content-type': 'text/html' }); s.end('<!doctype html><title>wgsl</title>'); });
await new Promise((r) => server.listen(0, '127.0.0.1', r));
const profile = fs.mkdtempSync(path.join(os.tmpdir(), 'wgsl-chrome-'));
const chrome = spawn(process.env.CHROME || 'google-chrome', ['--headless=new', '--remote-debugging-port=0', `--user-data-dir=${profile}`, '--no-first-run', '--no-sandbox', '--enable-unsafe-webgpu',
  '--enable-features=Vulkan', '--use-vulkan=swiftshader', '--use-webgpu-adapter=swiftshader', '--enable-unsafe-swiftshader', '--use-angle=swiftshader', '--use-gl=angle', `http://127.0.0.1:${server.address().port}/`], { stdio: 'ignore' });
const end = (status, why) => { if (why) console.log(why); chrome.on('exit', () => { fs.rmSync(profile, { recursive: true, force: true, maxRetries: 5 }); process.exit(status); }); chrome.kill(); server.close(); setTimeout(() => process.exit(status), 3000); };
chrome.on('error', (e) => { console.log(`Chrome did not start: ${e.message}`); process.exit(1); });
let page;
for (let i = 0; i < 100 && !page; i++) {
  await new Promise((r) => setTimeout(r, 200));
  try { const port = fs.readFileSync(path.join(profile, 'DevToolsActivePort'), 'utf8').split('\n')[0]; page = (await (await fetch(`http://127.0.0.1:${port}/json/list`)).json()).find((t) => t.type === 'page' && t.url.startsWith('http')); } catch { /* not there yet */ }
}
if (!page) end(1, 'Chrome gave no page');
else {
  const ws = new WebSocket(page.webSocketDebuggerUrl); await new Promise((r) => ws.addEventListener('open', r));
  const waiting = new Map(); let ids = 0;
  ws.addEventListener('message', (m) => { const d = JSON.parse(m.data); waiting.get(d.id)?.(d.result || { exceptionDetails: { exception: { description: d.error?.message } } }); waiting.delete(d.id); });
  const ask = (expression) => new Promise((r) => { const id = ++ids; waiting.set(id, r); ws.send(JSON.stringify({ id, method: 'Runtime.evaluate', params: { expression, awaitPromise: true, returnByValue: true } })); });
  setTimeout(() => end(1, 'Chrome gave no answer in 60 s'), 60000).unref();
  // The list shows the page's address while its document is still about:blank, which has no navigator.gpu.
  while (!(await ask("location.protocol === 'http:' && document.readyState === 'complete'")).result?.value) await new Promise((r) => setTimeout(r, 50));
  const inPage = async (code) => {
    const adapter = await navigator.gpu?.requestAdapter(); if (!adapter) throw new Error('no WebGPU adapter'); const device = await adapter.requestDevice(), out = [];
    for (const [name, text] of Object.entries(code)) for (const m of (await device.createShaderModule({ code: text }).getCompilationInfo()).messages) if (m.type === 'error') out.push(`${name}:${m.lineNum}: ${m.message}`);
    return out;
  };
  const r = await ask(`(${inPage})(${JSON.stringify(code)})`), bad = r.result?.value;
  if (!Array.isArray(bad)) end(1, r.exceptionDetails?.exception?.description || 'Chrome gave no answer');
  else end(bad.length || !Object.keys(code).length ? 1 : 0, bad.length ? bad.join('\n') : `${Object.keys(code).length} shaders compiled by Chrome`);
}
