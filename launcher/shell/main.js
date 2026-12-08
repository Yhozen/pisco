// SPDX-License-Identifier: GPL-2.0-or-later
// PISCO Play: a window around the launcher's pages, which `pisco serve` serves at http://127.0.0.1:7472/launcher/
// (docs/spec/local.md). The shell finds pisco, reuses a server of the same version or starts one, opens one window on
// /launcher/ (or the route a pisco:// link maps to), and stops the server it started when it quits. README.md says
// how to run it; test/smoke.mjs checks it.
//
// Environment (tests and development; a person sets none of these):
//   PISCO=<program>             the pisco to use when the app carries no kit of its own
//   PISCO_PORT=<n>              another port than 7472 (tests only: the saves of the page belong to the origin)
//   PISCO_LAUNCHER=<folder>     the launcher's built pages, passed to the pisco serve this starts
//   PISCO_TV=1                  the controller mode, as --tv: full screen, on /launcher/tv
//   PISCO_SHELL_GPU=swiftshader WebGPU on SwiftShader (Chromium's CPU Vulkan): for a machine with no GPU, as the tests
//   PISCO_SHELL_EXTERNAL=log    say a link for the system's browser on stdout instead of opening it (tests)
'use strict';
const { app, BrowserWindow, Menu, shell, session } = require('electron');
const { spawn, execFileSync } = require('node:child_process');
const fs = require('node:fs');
const os = require('node:os');
const path = require('node:path');

const PORT = +(process.env.PISCO_PORT || 7472);
const ORIGIN = `http://127.0.0.1:${PORT}`;
const checkout = path.resolve(__dirname, '../..');                     // when run from the repository
const isCheckout = !app.isPackaged && fs.existsSync(path.join(checkout, 'crates/pisco'));
const kit = app.isPackaged ? path.join(process.resourcesPath, 'kit') : null;

// --- switches, before the app is ready ---------------------------------------------------------------------------
// WebGPU: on by default in Chromium on macOS and Windows; on Linux behind a flag, and on Vulkan. The sound starts with
// the game, not after a click (the player shows its own start button). SwiftShader only when asked: it is the CPU.
if (process.platform === 'linux') {
  app.commandLine.appendSwitch('enable-unsafe-webgpu');
  app.commandLine.appendSwitch('enable-features', 'Vulkan');
}
if (process.env.PISCO_SHELL_GPU === 'swiftshader') {
  for (const [k, v] of [['use-vulkan', 'swiftshader'], ['use-webgpu-adapter', 'swiftshader'], ['enable-unsafe-swiftshader'], ['use-angle', 'swiftshader'], ['use-gl', 'angle']]) app.commandLine.appendSwitch(k, v);
}
app.commandLine.appendSwitch('autoplay-policy', 'no-user-gesture-required');
app.setName('PISCO Play');

// --- pisco:// links ----------------------------------------------------------------------------------------------
// pisco://play/<name> and pisco://install/<name> are the UI's /launcher/game/<name>?then=play|install. A name is
// [a-z0-9-]+ or @ns/name; anything else is refused here, before the window goes anywhere. Whether the catalogue has
// that app is the UI's to say.
const NAME = /^(@[a-z0-9-]+\/)?[a-z0-9-]+$/;
function route(link) {
  let u;
  try { u = new URL(link); } catch { return null; }
  if (u.protocol !== 'pisco:' || !['play', 'install'].includes(u.hostname) || u.search || u.hash || u.username || u.port) return null;
  const name = u.pathname.replace(/^\//, '').replace(/\/$/, '');      // not decoded: %2e is not a name's letter
  if (!NAME.test(name)) return null;
  return `/launcher/game/${name}?then=${u.hostname}`;
}
const linkIn = (argv) => argv.find((a) => typeof a === 'string' && a.toLowerCase().startsWith('pisco://'));
function routeOf(argv) {
  const link = linkIn(argv);
  if (!link) return null;
  const r = route(link);
  if (!r) console.error(`pisco-play: ${link}: not a link to an app (pisco://play/<name> or pisco://install/<name>): refused`);
  return r;
}

// --- one instance --------------------------------------------------------------------------------------------------
if (!app.requestSingleInstanceLock()) { app.quit(); return; }
if (app.isPackaged) { appImageEntry(); app.setAsDefaultProtocolClient('pisco'); }

// An AppImage is one file the person runs from anywhere, with no .desktop entry of its own on this computer unless a
// tool integrates it: without one, xdg-open has nothing to send pisco:// links to. So the app writes its entry
// (~/.local/share/applications/pisco-play.desktop, pointing at this AppImage, and its icon) when it is missing or
// points at another file; setAsDefaultProtocolClient then makes it the handler (xdg-mime)
function appImageEntry() {
  const image = process.env.APPIMAGE;
  if (process.platform !== 'linux' || !image) return;
  try {
    const data = process.env.XDG_DATA_HOME || path.join(os.homedir(), '.local/share');
    const file = path.join(data, 'applications/pisco-play.desktop'), icon = path.join(data, 'icons/hicolor/256x256/apps/pisco-play.png');
    const q = (s) => `"${s.replace(/["`$\\]/g, '\\$&')}"`;
    const entry = `[Desktop Entry]\nName=PISCO Play\nExec=${q(image)} --no-sandbox %U\nTerminal=false\nType=Application\nIcon=pisco-play\nStartupWMClass=pisco-play\nMimeType=x-scheme-handler/pisco;\nCategories=Game;\n`;
    if (fs.existsSync(file) && fs.readFileSync(file, 'utf8') === entry) return;
    fs.mkdirSync(path.dirname(file), { recursive: true });
    fs.writeFileSync(file, entry);
    const png = process.env.APPDIR && path.join(process.env.APPDIR, 'pisco-play.png');
    if (png && fs.existsSync(png)) { fs.mkdirSync(path.dirname(icon), { recursive: true }); fs.copyFileSync(png, icon); }
    console.log(`pisco-play: ${file} written (pisco:// links open this AppImage)`);
  } catch (e) { console.error(`pisco-play: the desktop entry: ${e.message}`); }
}

let win = null, server = null, ready = false, pending = routeOf(process.argv);
const tv = process.argv.includes('--tv') || process.env.PISCO_TV === '1';
// The first page: the library for a mouse, or with --tv the controller mode's row (docs/design/launcher/).
const HOME = tv ? '/launcher/tv' : '/launcher/';

function go(r) {
  if (!win || !ready) { pending = r; return; }
  win.loadURL(ORIGIN + r);
  if (win.isMinimized()) win.restore();
  win.show(); win.focus();
}
app.on('second-instance', (_e, argv) => {
  const r = routeOf(argv);
  if (r) go(r);
  else if (win) { if (win.isMinimized()) win.restore(); win.focus(); }
});
app.on('open-url', (e, link) => {                                          // macOS: a pisco:// link, even before ready
  e.preventDefault();
  const r = route(link);
  if (r) go(r); else console.error(`pisco-play: ${link}: refused`);
});

// --- pisco and its server ------------------------------------------------------------------------------------------
function findPisco() {
  const home = process.env.PISCO_HOME || path.join(os.homedir(), '.pisco');
  const tries = [kit && path.join(kit, 'bin/pisco'), process.env.PISCO, isCheckout && path.join(checkout, 'target/release/pisco'), path.join(home, 'bin/pisco')];
  return tries.find((p) => p && fs.existsSync(p)) || null;
}
function launcherPages() {
  if (process.env.PISCO_LAUNCHER) return process.env.PISCO_LAUNCHER;
  const tries = [kit && path.join(kit, 'launcher'), isCheckout && path.join(checkout, 'cloud/apps/launcher/dist')];
  return tries.find((d) => d && fs.existsSync(path.join(d, 'index.html'))) || null;     // else pisco looks for itself
}
async function serving() {
  try {
    const r = await fetch(`${ORIGIN}/v1/version`, { signal: AbortSignal.timeout(1500) });
    return r.ok ? (await r.json()).pisco ?? null : 'something else';
  } catch { return null; }
}
const log = [];
function keep(chunk) { for (const l of String(chunk).split('\n')) if (l.trim()) { log.push(l); if (log.length > 30) log.shift(); } }

// The server: same version answering -> reused; none -> started; another -> an error the person can act on
async function startServer() {
  const pisco = findPisco();
  if (!pisco) return { error: 'PISCO is not on this computer', detail: 'This app carries no pisco of its own, and none was found in ~/.pisco/bin. Install PISCO (docs/images.md#installing-pisco), or set PISCO to the program.' };
  let version;
  try { version = execFileSync(pisco, ['--version'], { encoding: 'utf8' }).split('\n')[0].replace(/^pisco /, '').trim(); }
  catch (e) { return { error: 'pisco did not start', detail: `${pisco} --version: ${e.message}` }; }
  const there = await serving();
  if (there === version) { console.log(`pisco-play: reusing pisco ${version} on ${ORIGIN}`); return { version }; }
  if (there) return { error: `Another PISCO is on port ${PORT}`, detail: `${there === 'something else' ? 'Something that is not pisco' : `pisco ${there}`} answers on ${ORIGIN}, and this app is pisco ${version}. Stop it (the pisco serve, pisco open or pisco launcher of that version, or the other app) and open this app again.` };
  const env = { ...process.env, PISCO_PORT: String(PORT) };
  const pages = launcherPages();
  if (pages) env.PISCO_LAUNCHER = pages;
  const t0 = Date.now();
  server = spawn(pisco, ['serve'], { env, stdio: ['ignore', 'pipe', 'pipe'] });
  server.stdout.on('data', (d) => { keep(d); process.stdout.write(d); });
  server.stderr.on('data', (d) => { keep(d); process.stderr.write(d); });
  let exited = null;
  server.on('exit', (code, signal) => { exited = signal || code; server = null; });
  for (let i = 0; i < 150; i++) {                                         // 15 s
    if (exited !== null) return { error: 'pisco serve stopped', detail: `${pisco} serve ended (${exited}):\n${log.join('\n')}` };
    if (await serving() === version) { console.log(`pisco-play: started pisco ${version} on ${ORIGIN} in ${Date.now() - t0} ms`); return { version }; }
    await new Promise((r) => setTimeout(r, 100));
  }
  stopServer();
  return { error: 'pisco serve did not answer', detail: `${pisco} serve did not answer on ${ORIGIN} in 15 s:\n${log.join('\n')}` };
}
function stopServer() {
  if (!server) return;
  const s = server; server = null;
  s.kill('SIGTERM');
  setTimeout(() => { try { s.kill('SIGKILL'); } catch {} }, 3000).unref();
}

// --- the window ----------------------------------------------------------------------------------------------------
const esc = (s) => String(s).replace(/[&<>"]/g, (c) => ({ '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;' })[c]);
function errorPage({ error, detail }) {
  const html = `<!doctype html><meta charset="utf-8"><title>PISCO Play</title><style>body{background:#0b0b0f;color:#e8e8ee;font:16px/1.5 system-ui,sans-serif;margin:12vh 10vw}h1{font-size:24px;font-weight:600}pre{white-space:pre-wrap;color:#a0a0b0;font-size:13px}</style><h1>${esc(error)}</h1><pre>${esc(detail)}</pre>`;
  return `data:text/html;charset=utf-8,${encodeURIComponent(html)}`;
}
const ours = (u) => { try { return new URL(u).origin === ORIGIN; } catch { return false; } };
function external(u) {
  let p; try { p = new URL(u).protocol; } catch { return; }
  if (p !== 'https:' && p !== 'http:') { console.error(`pisco-play: ${u}: not opened`); return; }
  if (process.env.PISCO_SHELL_EXTERNAL === 'log') console.log(`pisco-play: external ${u}`);
  else shell.openExternal(u);
}

function createWindow() {
  win = new BrowserWindow({
    width: 1280, height: 800, minWidth: 640, minHeight: 400, title: 'PISCO Play', backgroundColor: '#0b0b0f',
    autoHideMenuBar: true, fullscreen: tv, show: false,
    webPreferences: { contextIsolation: true, nodeIntegration: false, sandbox: true, spellcheck: false },
  });
  win.once('ready-to-show', () => win.show());
  setTimeout(() => win && !win.isVisible() && win.show(), 3000);
  const wc = win.webContents;
  // only this server's pages, in the window and in its frames; the rest goes to the system's browser
  wc.setWindowOpenHandler(({ url }) => { external(url); return { action: 'deny' }; });
  wc.on('will-frame-navigate', (e) => {
    const u = e.url;
    if (ours(u) || (!e.isMainFrame && (u === 'about:blank' || u === 'about:srcdoc'))) return;
    e.preventDefault();
    if (e.isMainFrame) external(u); else console.error(`pisco-play: a frame to ${u}: refused`);
  });
  wc.on('will-redirect', (e) => { if (!ours(e.url)) e.preventDefault(); });
  // keys: F11 is full screen. Nothing else is taken from the page: the window has no menu with reload, close or
  // zoom (Linux and Windows have none at all), so F5, Ctrl+R, Ctrl+W, Alt+arrows reach the game (Doom strafes with
  // Alt) and the browser does nothing with them. Esc is the game's (docs/player.md: held, it gives the keyboard back)
  wc.on('before-input-event', (e, input) => {
    if (input.type === 'keyDown' && input.key === 'F11' && !input.control && !input.alt && !input.meta) {
      e.preventDefault();
      win.setFullScreen(!win.isFullScreen());
      console.log(`pisco-play: F11: full screen ${win.isFullScreen() ? 'on' : 'off'}`);
    }
  });
  wc.on('zoom-changed', () => wc.setZoomFactor(1));                   // Ctrl and the wheel: no zoom (pinch has none by default)
  win.on('closed', () => { win = null; });
}

// What the pages may ask for: full screen, the pointer and the keyboard (a game's mouse and Esc), sound; from this
// server's pages only. The gamepad needs no permission (the player's frame has allow="gamepad")
const ALLOWED = new Set(['fullscreen', 'pointerLock', 'keyboardLock', 'clipboard-sanitized-write', 'persistent-storage']);
function permissions() {
  const s = session.defaultSession;
  s.setPermissionRequestHandler((wc, permission, cb, details) => cb(ALLOWED.has(permission) && ours(details.requestingUrl || wc.getURL())));
  s.setPermissionCheckHandler((_wc, permission, origin) => ALLOWED.has(permission) && ours(origin));
}

function menu() {
  if (process.platform !== 'darwin') { Menu.setApplicationMenu(null); return; }
  // macOS keeps its app menu (Quit, Hide) and Edit (copy and paste in the UI's fields); no reload, close or zoom
  Menu.setApplicationMenu(Menu.buildFromTemplate([{ role: 'appMenu' }, { role: 'editMenu' }, { label: 'Window', submenu: [{ role: 'minimize' }, { role: 'togglefullscreen' }] }]));
}

app.whenReady().then(async () => {
  menu();
  permissions();
  createWindow();
  const t0 = Date.now();
  const s = await startServer();
  if (!win) return;
  if (s.error) { console.error(`pisco-play: ${s.error}: ${s.detail}`); win.loadURL(errorPage(s)); return; }
  ready = true;
  const r = pending || HOME;
  pending = null;
  await win.loadURL(ORIGIN + r).catch((e) => console.error(`pisco-play: ${ORIGIN + r}: ${e.message}`));
  console.log(`pisco-play: window on ${ORIGIN + r} in ${Date.now() - t0} ms`);
});
app.on('window-all-closed', () => app.quit());
app.on('activate', () => { if (!win && app.isReady()) { createWindow(); if (ready) win.loadURL(ORIGIN + HOME); } });
app.on('will-quit', stopServer);
process.on('exit', stopServer);
for (const sig of ['SIGINT', 'SIGTERM']) process.on(sig, () => app.quit());
