// SPDX-License-Identifier: GPL-2.0-or-later
// node tests/wgsl-chrome.mjs <folder>: every .wgsl file of the folder compiled by headless Chrome (createShaderModule).
// naga takes some WGSL that Chrome refuses (`a && b || c` without brackets), so what a page runs is asked of Chrome.
// Prints what is refused and why; exit status 1 then, or when Chrome has no WebGPU. The page is opened by
// tools/run-chrome.mjs, which ends its Chrome, removes its profile and gives up after 60 s (status 124). Environment:
// CHROME, TIMEOUT.
import { spawn } from 'node:child_process'; import fs from 'node:fs'; import http from 'node:http'; import path from 'node:path'; import { fileURLToPath } from 'node:url';
const dir = process.argv[2]; if (!dir) { console.error('usage: wgsl-chrome.mjs <folder>'); process.exit(2); }
const code = Object.fromEntries(fs.readdirSync(dir).filter((f) => f.endsWith('.wgsl')).sort().map((f) => [f, fs.readFileSync(path.join(dir, f), 'utf8')]));
if (!Object.keys(code).length) { console.log(`no .wgsl file in ${dir}`); process.exit(1); }
const inPage = async () => {
  let status = 1;
  try {
    const code = await (await fetch('/shaders')).json(), adapter = await navigator.gpu?.requestAdapter(); if (!adapter) throw new Error('no WebGPU adapter');
    const device = await adapter.requestDevice(); let refused = 0;
    const errors = async (code) => (await device.createShaderModule({ code }).getCompilationInfo()).messages.filter((m) => m.type === 'error');
    for (const [name, text] of Object.entries(code)) for (const m of await errors(text)) { refused++; console.log(`${name}:${m.lineNum}: ${m.message}`); }
    // (a device that was lost has no message for any shader: a wrong one, asked last, must have one)
    if (!(await errors('fn wrong( { }')).length) throw new Error('Chrome lost its GPU device');
    if (!refused) { status = 0; console.log(`${Object.keys(code).length} shaders compiled by Chrome`); }
  } catch (e) { console.log(String(e)); }
  console.log(`pisco exit ${status}`);
};
const server = http.createServer((q, s) => { const shaders = q.url === '/shaders'; s.writeHead(200, { 'content-type': shaders ? 'application/json' : 'text/html' }); s.end(shaders ? JSON.stringify(code) : `<!doctype html><title>wgsl</title><script>(${inPage})()</script>`); });
await new Promise((r) => server.listen(0, '127.0.0.1', r));
const run = spawn(process.execPath, [fileURLToPath(new URL('../tools/run-chrome.mjs', import.meta.url))], { stdio: 'inherit', env: { TIMEOUT: '60', ...process.env, DURATION: '', WORKERS: '', NET: '', URL: `http://127.0.0.1:${server.address().port}/` } });
for (const signal of ['SIGTERM', 'SIGINT', 'SIGHUP']) process.on(signal, () => run.kill(signal));
run.on('exit', (status) => process.exit(status ?? 1));
