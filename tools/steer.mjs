// SPDX-License-Identifier: GPL-2.0-or-later
// Steers an app that tools/run-chrome.mjs has open, step by step, from outside the page:
//   node tools/steer.mjs <port> '<command> ; <command> ...'
// <port> is Chrome's DevTools port: STEER=1 node tools/run-chrome.mjs ... prints it ("steer: DevTools port <n>").
// A scripted session (SW_SESSION) plays its steps by the clock from the start, and drifts where an app's own timing
// differs from run to run. This is for finding the way: the app stays open, a step is sent, a picture is taken, the
// next step is chosen. Keys and buttons are Chrome's own input events, so the page takes them as a person's.
// Commands, separated by " ; " (with the spaces):
//   key <code> down|up        a key by its KeyboardEvent.code: KeyW, Digit1, Enter, Escape, Space, ArrowUp, F5, ShiftLeft
//   tap <code> [ms]           the key down, ms later (default 100) up
//   wait <ms>
//   lock                      the page is told that it holds the pointer. A page passes relative motion and buttons on
//                             only while it does, and headless Chrome grants no pointer lock. After each load of the page.
//   move <dx> [dy] [ms]       relative mouse motion, spread over ms (default 400) in steps of 20 ms: the page's own
//                             mousemove events with movementX and movementY (needs `lock`)
//   button <left|right|middle> down|up    a mouse button, at the middle of the app's picture
//   click [left|right|middle]             the button down and, 80 ms later, up
//   at <x> <y> [click]        the pointer moved to that point of the app's picture, 0 to 1 across and down, and the
//                             left button pressed there (an app that takes the pointer's place: a touch, a cursor)
//   shot <name>               the frame the GPU back end presents next, saved by the runner's server as
//                             <shots>/<name>.png (window.swGpu.shot; the page says so on its console)
//   snap <file>               a screenshot of the page, written to <file>.png
//   reload | goto <address>   the page loaded again (a new app process, the same browser profile), or another address
//   eval <expression>         JavaScript in the page; its value is printed as JSON
// Each command prints one line when it has something to say; an unknown one ends the program with status 2.
import fs from 'node:fs';
const [port, ...rest] = process.argv.slice(2);
if (!+port || !rest.length) { console.error("usage: node tools/steer.mjs <DevTools port> '<command> ; <command> ...' (the commands: the head of tools/steer.mjs)"); process.exit(2); }
const cmds = rest.join(' ').split(/\s;\s/).map((s) => s.trim()).filter(Boolean);
let list;
try { list = await (await fetch(`http://127.0.0.1:${port}/json/list`)).json(); } catch (e) { console.error(`steer: no Chrome answers on DevTools port ${port} (${e.cause?.code || e.message})`); process.exit(1); }
const page = list.find((t) => t.type === 'page');
if (!page) { console.error(`steer: Chrome on port ${port} has no page`); process.exit(1); }
const ws = new WebSocket(page.webSocketDebuggerUrl); await new Promise((ok, no) => { ws.addEventListener('open', ok); ws.addEventListener('error', () => no(new Error('the page did not take the connection'))); });
let id = 0; const waiting = new Map();
ws.addEventListener('message', (m) => { const d = JSON.parse(m.data); if (d.id && waiting.has(d.id)) { waiting.get(d.id)(d); waiting.delete(d.id); } });
const ask = (method, params = {}) => new Promise((r) => { waiting.set(++id, r); ws.send(JSON.stringify({ id, method, params })); });
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));
// a key's Windows virtual key and its KeyboardEvent.key, from its code
const VK = { Backspace: 8, Tab: 9, Enter: 13, ShiftLeft: 16, ShiftRight: 16, ControlLeft: 17, ControlRight: 17, AltLeft: 18, AltRight: 18, Escape: 27, Space: 32, PageUp: 33, PageDown: 34, End: 35, Home: 36,
  ArrowLeft: 37, ArrowUp: 38, ArrowRight: 39, ArrowDown: 40, Insert: 45, Delete: 46 };
const vk = (code) => VK[code] ?? (/^Key[A-Z]$/.test(code) ? code.charCodeAt(3) : /^Digit\d$/.test(code) ? code.charCodeAt(5) : /^F\d+$/.test(code) ? 111 + +code.slice(1) : 0);
const keyName = (code) => /^Key[A-Z]$/.test(code) ? code[3].toLowerCase() : /^Digit\d$/.test(code) ? code[5] : code === 'Space' ? ' ' : code.replace(/(Left|Right)$/, (s) => (/^(Shift|Control|Alt)/.test(code) ? '' : s));
const key = (code, down) => ask('Input.dispatchKeyEvent', { type: down ? 'rawKeyDown' : 'keyUp', code, key: keyName(code), windowsVirtualKeyCode: vk(code), nativeVirtualKeyCode: vk(code) });
const evalJs = async (expression) => { const r = await ask('Runtime.evaluate', { expression, awaitPromise: true, returnByValue: true }); return r.result?.exceptionDetails ? `error: ${r.result.exceptionDetails.exception?.description || r.result.exceptionDetails.text}` : r.result?.result?.value; };
// a point of the app's picture (the page's canvas), 0 to 1 across and down, in the page's own pixels
const point = async (fx, fy) => { const r = JSON.parse(await evalJs(`JSON.stringify(document.querySelector('canvas')?.getBoundingClientRect() || null)`)); if (!r) throw new Error('the page has no canvas'); return { x: r.x + r.width * fx, y: r.y + r.height * fy }; };
const button = async (name, down, p) => ask('Input.dispatchMouseEvent', { type: down ? 'mousePressed' : 'mouseReleased', ...(p || await point(0.5, 0.5)), button: name, clickCount: 1 });
const BUTTONS = ['left', 'right', 'middle'];
let status = 0;
try {
  for (const c of cmds) {
    const [op, ...a] = c.split(/\s+/);
    if (op === 'key' && a[0] && (a[1] === 'down' || a[1] === 'up')) await key(a[0], a[1] === 'down');
    else if (op === 'tap' && a[0]) { await key(a[0], true); await sleep(+(a[1] || 100)); await key(a[0], false); }
    else if (op === 'wait') await sleep(+a[0]);
    else if (op === 'lock') console.log(`lock: ${await evalJs(`(Object.defineProperty(document, 'pointerLockElement', { get: () => document.querySelector('canvas'), configurable: true }), document.pointerLockElement ? 'the page holds the pointer' : 'the page has no canvas')`)}`);
    else if (op === 'move') {
      const dx = +a[0], dy = +(a[1] || 0), ms = +(a[2] || 400), n = Math.max(1, Math.round(ms / 20)); let sx = 0, sy = 0;
      for (let i = 1; i <= n; i++) {
        const x = Math.round(dx * i / n), y = Math.round(dy * i / n);
        if (x !== sx || y !== sy) await evalJs(`dispatchEvent(new MouseEvent('mousemove', { movementX: ${x - sx}, movementY: ${y - sy}, bubbles: true }))`);
        sx = x; sy = y; await sleep(20);
      }
    }
    else if (op === 'button' && BUTTONS.includes(a[0]) && (a[1] === 'down' || a[1] === 'up')) await button(a[0], a[1] === 'down');
    else if (op === 'click' && (!a[0] || BUTTONS.includes(a[0]))) { const p = await point(0.5, 0.5); await button(a[0] || 'left', true, p); await sleep(80); await button(a[0] || 'left', false, p); }
    else if (op === 'at' && a.length >= 2) {
      const p = await point(+a[0], +a[1]);
      await ask('Input.dispatchMouseEvent', { type: 'mouseMoved', x: p.x - 3, y: p.y - 3 }); await sleep(100); await ask('Input.dispatchMouseEvent', { type: 'mouseMoved', ...p }); await sleep(300);
      if (a[2] === 'click') { await button('left', true, p); await sleep(80); await button('left', false, p); }
    }
    else if (op === 'shot' && a[0]) console.log(`shot: ${await evalJs(`(window.swGpu ? (window.swGpu.shot(${JSON.stringify(a[0])}), 'asked for ${a[0].replace(/[^\w.-]/g, '_')}') : 'the page has no GPU back end')`)}`);
    else if (op === 'snap' && a[0]) { const r = await ask('Page.captureScreenshot', { format: 'png' }), f = a[0].endsWith('.png') ? a[0] : `${a[0]}.png`; fs.writeFileSync(f, Buffer.from(r.result.data, 'base64')); console.log(`snap: ${f}`); }
    else if (op === 'reload') await ask('Page.reload', {});
    else if (op === 'goto' && a[0]) await ask('Page.navigate', { url: a[0] });
    else if (op === 'eval' && a.length) console.log(JSON.stringify(await evalJs(c.replace(/^eval\s+/, '')) ?? null));
    else { console.error(`steer: not a command: ${c}`); status = 2; break; }
  }
} catch (e) { console.error(`steer: ${e.message}`); status = 1; }
ws.close();
process.exit(status);
