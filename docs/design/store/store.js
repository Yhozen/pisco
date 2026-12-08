// SPDX-License-Identifier: GPL-2.0-or-later
// PISCO's store, the mock's components. Plain functions that return HTML or wire an element: each is one component
// of docs/design/store.md, written so that it becomes an Effect UI component (a Model, Messages, update, view) by
// moving its state into a Model. No framework, no build step.
import { APPS, SYSTEMS, KINDS, LEVELS, byName, mb } from './data.js';
import { OUTPUT_HTML } from './output.js';

export const $ = (s, el = document) => el.querySelector(s);
export const $$ = (s, el = document) => [...el.querySelectorAll(s)];
const esc = (s) => String(s ?? '').replace(/[&<>"]/g, (c) => ({ '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;' }[c]));
export const q = new URLSearchParams(location.search);

// ---- Icons: drawn here, one stroke weight ----
const svg = (d, extra = '') => `<svg class="icon" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.75" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true" ${extra}>${d}</svg>`;
export const ICON = {
  play: '<svg viewBox="0 0 24 24" aria-hidden="true"><path d="M7 4.5v15a1 1 0 0 0 1.5.86l12.5-7.5a1 1 0 0 0 0-1.72L8.5 3.64A1 1 0 0 0 7 4.5Z" fill="currentColor"/></svg>',
  search: svg('<circle cx="11" cy="11" r="7"/><path d="m20 20-3.5-3.5"/>'),
  copy: svg('<rect x="9" y="9" width="11" height="11" rx="2"/><path d="M5 15V5a2 2 0 0 1 2-2h8"/>'),
  check: svg('<path d="m5 12.5 4.5 4.5L19 7.5"/>', 'stroke-width="2.5"'),
  full: svg('<path d="M4 9V4h5M20 9V4h-5M4 15v5h5M20 15v5h-5"/>'),
  restart: svg('<path d="M4 12a8 8 0 1 0 2.4-5.7L4 8.5"/><path d="M4 4v4.5h4.5"/>'),
  stop: svg('<rect x="6" y="6" width="12" height="12" rx="1.5"/>'),
  share: svg('<path d="M12 15V3M7.5 7.5 12 3l4.5 4.5"/><path d="M5 12v7a2 2 0 0 0 2 2h10a2 2 0 0 0 2-2v-7"/>'),
  file: svg('<path d="M14 3H7a2 2 0 0 0-2 2v14a2 2 0 0 0 2 2h10a2 2 0 0 0 2-2V8z"/><path d="M14 3v5h5"/>'),
  drop: svg('<path d="M12 4v11M7.5 10.5 12 15l4.5-4.5"/><path d="M4 16v3a2 2 0 0 0 2 2h12a2 2 0 0 0 2-2v-3"/>'),
  shield: svg('<path d="M12 3 5 6v5c0 4.5 3 8.5 7 10 4-1.5 7-5.5 7-10V6z"/><path d="m9 12 2 2 4-4"/>'),
  sun: svg('<circle cx="12" cy="12" r="4"/><path d="M12 2v2M12 20v2M4.9 4.9l1.4 1.4M17.7 17.7l1.4 1.4M2 12h2M20 12h2M4.9 19.1l1.4-1.4M17.7 6.3l1.4-1.4"/>'),
  moon: svg('<path d="M20 14.5A8 8 0 0 1 9.5 4a8 8 0 1 0 10.5 10.5Z"/>'),
  keyboard: svg('<rect x="2.5" y="6" width="19" height="12" rx="2"/><path d="M6 10h.01M10 10h.01M14 10h.01M18 10h.01M7 14h10"/>'),
  arrow: svg('<path d="M5 12h14M13 6l6 6-6 6"/>'),
  terminal: svg('<rect x="3" y="4" width="18" height="16" rx="2"/><path d="m7 9 3 3-3 3M13 15h4"/>'),
};

// ---- Theme: the system's, or one the person chose (kept). ?theme= forces one for screenshots ----
export function initTheme() {
  const forced = q.get('theme'), kept = localStorage.getItem('pisco-theme');
  const set = (t) => { if (t) document.documentElement.dataset.theme = t; else delete document.documentElement.dataset.theme; };
  set(forced || kept);
  return () => {
    const now = document.documentElement.dataset.theme || (matchMedia('(prefers-color-scheme: dark)').matches ? 'dark' : 'light');
    const next = now === 'dark' ? 'light' : 'dark'; set(next); localStorage.setItem('pisco-theme', next);
    $$('.theme-switch').forEach((b) => { b.innerHTML = next === 'dark' ? ICON.sun : ICON.moon; b.setAttribute('aria-label', next === 'dark' ? 'Use the light theme' : 'Use the dark theme'); });
  };
}

// Where this page runs: on the web, or served by PISCO on the person's computer (rung 2). The mock says so with
// ?place=machine; the real store knows it from where it was served.
export const PLACE = q.get('place') === 'machine' || document.documentElement.dataset.place === 'machine' ? 'machine' : 'web';

// ---- SiteBar, TabBar, SiteFoot ----
const NAV = [['index.html', 'Home'], ['apps.html', 'Apps'], ['check.html', 'Your file'], ['library.html', 'Library'], ['get.html', 'Get PISCO']];
export function siteBar(current) {
  const link = (h) => (PLACE === 'machine' ? `${h}${h.includes('?') ? '&' : '?'}place=machine` : h);
  const nav = NAV.filter(([h]) => PLACE === 'machine' ? h !== 'get.html' : h !== 'library.html');
  const dark = (document.documentElement.dataset.theme || (matchMedia('(prefers-color-scheme: dark)').matches ? 'dark' : 'light')) === 'dark';
  return `<header class="site-bar"><div class="site-bar__inner">
    <a class="wordmark" href="${link('index.html')}"><span class="wordmark__light" aria-hidden="true"></span>PISCO</a>
    <nav class="site-nav" aria-label="Main">${nav.map(([h, t]) => `<a href="${link(h)}"${h === current ? ' aria-current="page"' : ''}>${t}</a>`).join('')}</nav>
    <div class="site-bar__end">
      <span class="place" data-place="${PLACE}" title="${PLACE === 'machine' ? 'Served by PISCO on this computer: apps you build stay here' : 'The store on the web: nothing is installed'}">${PLACE === 'machine' ? 'On this computer' : 'On the web'}</span>
      <a class="button button--quiet button--icon" href="${link('apps.html')}#search" aria-label="Search apps">${ICON.search}</a>
      <button class="theme-switch" type="button" aria-label="${dark ? 'Use the light theme' : 'Use the dark theme'}">${dark ? ICON.sun : ICON.moon}</button>
    </div></div></header>`;
}
export function tabBar(current) {
  const nav = NAV.filter(([h]) => PLACE === 'machine' ? h !== 'get.html' : h !== 'library.html');
  return `<nav class="tab-bar" aria-label="Main">${nav.map(([h, t]) => `<a href="${PLACE === 'machine' ? h + '?place=machine' : h}"${h === current ? ' aria-current="page"' : ''}>${t}</a>`).join('')}</nav>`;
}
export function siteFoot() {
  return `<footer class="site-foot"><div class="page site-foot__grid">
    <p style="max-width:34em">PISCO rebuilds programs made for other machines so they run in a browser tab, or on your computer.
      We never host a game, and a file you give PISCO never leaves your computer.</p>
    <p class="row"><a href="https://github.com/Yhozen/pisco">Source code</a><a href="https://github.com/Yhozen/pisco/blob/main/docs/how-it-works.md">How it works</a><a href="https://yhozen.github.io/pisco/">Changelog</a><a href="https://github.com/Yhozen/pisco/blob/main/docs/status.md">What runs</a></p>
  </div></footer>`;
}

// ---- Small pieces ----
export const systemDot = (sys, tag = 'span') => `<${tag} class="system" data-system="${sys}">${esc(SYSTEMS[sys].label)}</${tag}>`;
export const kindBadge = (k) => `<span class="kind" data-kind="${k}" title="${esc(KINDS[k].what)}">${esc(KINDS[k].label)}</span>`;
export const levelMeter = (lv, big = false) => lv ? `<span class="level${big ? ' level--lg' : ''}" data-level="${lv}" role="meter" aria-valuemin="0" aria-valuemax="3" aria-valuenow="${LEVELS[lv].rank}" aria-label="Checked: ${LEVELS[lv].label}" title="${esc(LEVELS[lv].what)}"><span class="level__track" aria-hidden="true"><i></i><i></i><i></i></span>${LEVELS[lv].label}</span>` : '';
export const command = (cmd, label = 'Copy') => `<div class="command"><code>${esc(cmd)}</code><button class="button" type="button" data-copy="${esc(cmd)}">${ICON.copy}<span>${label}</span></button></div>`;

// ---- Poster: a frame from our own run (Doom), what a program prints, or a title card ----
export function poster(app, { standin = false } = {}) {
  const p = app.poster || { type: 'title' };
  if (p.type === 'frame') return `<div class="poster" data-system="${app.system}"><img src="${p.src}" alt="${esc(p.alt)}" width="640" height="400" loading="lazy" decoding="async"></div>`;
  if (p.type === 'text') return `<div class="poster poster--text term" data-wide="${p.src === 'fastfetch' || p.src === 'neofetch' ? 'yes' : 'no'}" data-system="${app.system}"><pre aria-label="What ${esc(app.title)} prints">${OUTPUT_HTML[p.src] || ''}</pre></div>`;
  return `<div class="poster poster--title" data-system="${app.system}">
    ${standin ? '<div class="poster__standin" aria-hidden="true"></div><span class="poster__standin-label">STAND-IN FRAME</span>' : ''}
    <span class="poster__year">${app.year || ''}</span>
    <span class="poster__name">${esc(app.title)}${app.subtitle ? `<small>${esc(app.subtitle)}</small>` : ''}</span>
    <span class="poster__system" data-system="${app.system}">${esc(SYSTEMS[app.system].label)}</span></div>`;
}

// ---- AppCard ----
export function appCard(app, opts = {}) {
  const href = `app.html?app=${app.name}${PLACE === 'machine' ? '&place=machine' : ''}`;
  return `<article class="app-card" data-name="${app.name}" data-kind="${app.kind}" data-system="${app.system}" data-type="${app.type}">
    <div class="app-card__corner">${kindBadge(app.kind)}</div>
    ${poster(app, opts)}
    <h3 class="app-card__title"><a href="${href}">${esc(app.title)}</a>${app.subtitle ? ` <small>${esc(app.subtitle)}</small>` : ''}</h3>
    <div class="app-card__meta">${systemDot(app.system)}${app.year ? `<span class="t-small muted num">${app.year}</span>` : ''}${levelMeter(app.level)}</div>
    ${opts.blurb === false ? '' : `<p class="app-card__blurb">${esc(app.blurb)}</p>`}
  </article>`;
}

// ---- Copy buttons, theme switch: wired once per page ----
export function wire(current) {
  const toggle = initTheme();
  document.body.insertAdjacentHTML('afterbegin', siteBar(current));
  document.body.insertAdjacentHTML('beforeend', siteFoot() + tabBar(current) + '<div class="toast-viewport" role="region" aria-label="Notifications" aria-live="polite"></div>');
  document.addEventListener('click', async (e) => {
    const t = e.target.closest('[data-copy]'); if (t) { try { await navigator.clipboard.writeText(t.dataset.copy); } catch {} toast('Copied. Paste it in a terminal.'); }
    if (e.target.closest('.theme-switch')) toggle();
  });
}
export function toast(text, ms = 2600) {
  const v = $('.toast-viewport'); if (!v) return;
  const t = document.createElement('div'); t.className = 'toast'; t.textContent = text; v.append(t);
  setTimeout(() => { t.dataset.endingStyle = ''; setTimeout(() => t.remove(), 400); }, ms);
}

// ---- Player: the stage around a real PISCO page (web/browser of pisco 0.2.0), in an iframe ----
// Where the mocks are served by serve.sh, each published app is at /files/<n>/ and the page at /browser/.
const SERVED = { doom: 0, fastfetch: 1, neofetch: 2, cowsay: 3, hello32: 4, hello64: 5, 'linux-hello': 6 };
let canRunCache;
export async function canRun(app) {
  canRunCache ??= (async () => {
    if (!crossOriginIsolated) return { ok: false, why: 'isolation' };
    const page = await fetch('/browser/index.html', { method: 'HEAD' }).then((r) => r.ok).catch(() => false);
    if (!page) return { ok: false, why: 'no-page' };
    const gpu = !!(navigator.gpu && await navigator.gpu.requestAdapter().catch(() => null));
    return { ok: true, gpu };
  })();
  const r = await canRunCache;
  if (!r.ok) return r;
  if (!(app.name in SERVED)) return { ok: false, why: 'not-served' };
  if (app.needsGpu && !r.gpu) return { ok: false, why: 'gpu' };
  return { ok: true };
}

const fmtS = (s) => s < 60 ? `${s.toFixed(1)} s` : `${Math.floor(s / 60)} min ${Math.round(s % 60)} s`;

// The player's states (store.md): idle, unsupported, fetching, compiling, starting, running, fullscreen,
// stopped, crashed; a save is a toast over running.
export function player(root, app, { autostart = false } = {}) {
  const screen = $('.stage__screen', root), bar = $('.stage__bar', root);
  const state = { name: 'idle', t0: 0, firstFrame: null, steps: [] };
  const verb = app.type === 'game' ? 'Play' : 'Run';
  const size = app.download ? mb(app.download.bytes) : app.imageSize || '';
  const when = app.measured?.firstFrame ? `first picture ${app.measured.firstFrame} s after the click, here` : app.measured?.done ? `done ${app.measured.done} s after the click, here` : '';

  const show = (name, html, barHtml) => {
    state.name = name; root.dataset.state = name;
    $$('.player-layer', screen).forEach((e) => e.remove());
    if (html) screen.insertAdjacentHTML('beforeend', `<div class="player-layer start-wrap" style="position:relative;z-index:3;display:grid;place-items:center;width:100%;height:100%">${html}</div>`);
    bar.innerHTML = barHtml ?? '';
  };
  const barIdle = () => `<span class="stage__status"><span class="light"></span>${esc(app.title)}</span>${systemDot(app.system)}<span class="grow"></span><span class="num">${size}</span>`;

  function idle() {
    $('.poster', screen)?.removeAttribute('hidden'); $('.stage__frame', screen)?.remove(); $('video', screen)?.remove();
    show('idle', `<div class="scrim"></div><div class="start">
      <button class="start__button" type="button" data-act="start" aria-label="${verb} ${esc(app.title)}">${ICON.play}</button>
      <span class="start__label">${verb} ${esc(app.title)}</span>
      <span class="start__note">${[size, when].filter(Boolean).join(' · ')}</span></div>`, barIdle());
  }
  function unsupported(why) {
    const gpu = why === 'gpu';
    const text = !app.needsGpu && app.poster?.type === 'text';
    show('unsupported', `<div class="scrim" style="background:rgba(0,0,0,.72)"></div><div class="player-state">
      <span class="t-label" style="color:#9a958a">${gpu ? 'This browser cannot draw it' : 'Cannot run here'}</span>
      <h3>${gpu ? `${esc(app.title)} needs WebGPU, which this browser does not have.` : `${esc(app.title)} cannot run in this page.`}</h3>
      <p>${gpu ? 'Chrome and Edge 113 or later have it on Windows, macOS and ChromeOS; Safari since macOS 26. On Linux, Chrome needs it turned on (chrome://flags, “Unsafe WebGPU”).'
        : why === 'isolation' ? 'This page was not served with the headers a program needs to share memory between its threads. It works on the store’s own site.' : 'This copy of the page has no player beside it.'}</p>
      <div class="row">${app.recording ? `<button class="button button--power" type="button" data-act="recording">Watch a recording</button>` : text ? `<button class="button button--power" type="button" data-act="transcript">Show what it printed</button>` : ''}
        <a class="button" href="get.html">Run it on your computer</a></div></div>`,
      `<span class="stage__status"><span class="light" data-bad></span>Not running</span><span class="grow"></span><span>${gpu ? 'No WebGPU' : 'No shared memory'}</span>`);
  }
  function recording() {
    $('.poster', screen)?.setAttribute('hidden', '');
    show('recording', '', `<span class="stage__status"><span class="light"></span>A recording, not ${esc(app.title)} itself</span><span class="grow"></span><span>Recorded with pisco 0.2.0 in Chrome</span><button class="button" type="button" data-act="idle">Back</button>`);
    screen.insertAdjacentHTML('beforeend', `<video class="stage__frame" src="${app.recording}" autoplay loop playsinline controls muted aria-label="A recording of ${esc(app.title)} running in PISCO"></video>`);
  }
  function transcript() {
    $('.poster', screen)?.removeAttribute('hidden');
    show('transcript', '', `<span class="stage__status"><span class="light"></span>What ${esc(app.title)} printed when we ran it</span><span class="grow"></span><button class="button" type="button" data-act="idle">Back</button>`);
  }
  function progress(steps) {
    const rows = steps.map((s) => `<li data-state="${s.state}"><span>${esc(s.label)}</span><span class="num">${s.note || ''}</span></li>`).join('');
    show(steps.find((s) => s.state === 'now')?.id || 'starting', `<div class="scrim" style="background:rgba(0,0,0,.78)"></div><div class="player-state">
      <span class="t-label" style="color:#9a958a">Starting ${esc(app.title)}</span><ol class="steps" role="list">${rows}</ol>
      <div class="progress" data-indeterminate role="progressbar" aria-label="Starting ${esc(app.title)}"><div class="progress__track"><div class="progress__indicator"></div></div></div></div>`,
      `<span class="stage__status"><span class="light" data-on></span>Starting</span><span class="grow"></span><span class="num">${fmtS((performance.now() - state.t0) / 1000)}</span><button class="button" type="button" data-act="stop">Cancel</button>`);
  }
  function running() {
    const s = state.firstFrame;
    show('running', '', `<span class="stage__status"><span class="light" data-on></span>Running</span>
      <span class="num">${s ? `${app.needsGpu ? 'first picture' : 'first line'} at ${fmtS(s)}` : ''}</span><span class="grow"></span>
      ${app.needsGpu || app.type === 'game' ? `<span class="keys-pill" data-keys>${ICON.keyboard}<span data-keys-text>Click the game to give it the keyboard</span></span>` : ''}
      <button class="button" type="button" data-act="restart" aria-label="Start again">${ICON.restart}</button>
      <button class="button" type="button" data-act="full">${ICON.full}<span>Full screen</span></button>
      <button class="button" type="button" data-act="stop">${ICON.stop}<span>Stop</span></button>`);
  }
  function stopped(code, ran) {
    if (app.needsGpu) $('.stage__frame', screen)?.classList.add('is-dim');
    show('stopped', `<div class="scrim" style="background:rgba(0,0,0,.55)"></div><div class="player-state" style="text-align:center;justify-items:center">
      <h3>${esc(app.title)} ${app.type === 'game' ? 'has ended' : 'finished'}.</h3><p>${ran ? `It ran for ${fmtS(ran)}.` : ''} ${app.saves ? esc(app.saves) : ''}</p>
      <div class="row"><button class="button button--power" type="button" data-act="start">${verb} again</button></div></div>`,
      `<span class="stage__status"><span class="light" data-ok></span>${app.type === 'game' ? 'Ended' : `Finished${code !== undefined ? `, exit ${code}` : ''}`}</span>${state.firstFrame && !app.needsGpu ? `<span class="num">first line at ${fmtS(state.firstFrame)}, done at ${fmtS(state.ended || ran)}</span>` : ''}<span class="grow"></span><button class="button" type="button" data-act="start" aria-label="Run again">${ICON.restart}</button><button class="button" type="button" data-act="share">${ICON.share}<span>Share</span></button>`);
    if (!app.needsGpu) { $$('.player-layer', screen).forEach((e) => e.remove()); }
  }
  function crashed(code, line, after) {
    show('crashed', `<div class="scrim" style="background:rgba(0,0,0,.8)"></div><div class="player-state">
      <span class="t-label" style="color:#ef6a5a">Stopped unexpectedly</span><h3>${esc(app.title)} stopped after ${fmtS(after ?? (performance.now() - state.t0) / 1000)}.</h3>
      <p>The program asked for something PISCO does not do yet. Starting again usually gets past it; if it does not, the report says where it stopped.</p>
      <pre class="mono" style="margin:0;padding:.6rem .7rem;border-radius:6px;background:rgba(255,255,255,.06);color:#cfcabf;font-size:.75rem;white-space:pre-wrap">${esc(line || `exit ${code}`)}</pre>
      <div class="row"><button class="button button--power" type="button" data-act="start">Start again</button><button class="button" type="button" data-copy="${esc(`${app.name} (pisco 0.2.0): ${line || 'exit ' + code}`)}">Copy the report</button></div></div>`,
      `<span class="stage__status"><span class="light" data-bad></span>Stopped, exit ${code ?? '?'}</span>`);
  }

  async function start() {
    const can = await canRun(app);
    if (!can.ok) return unsupported(can.why);
    state.t0 = performance.now(); state.firstFrame = null;
    const steps = [
      { id: 'fetching', label: `Getting ${app.title}`, note: size, state: 'now' },
      { id: 'compiling', label: 'Preparing its code for this computer', note: '', state: 'next' },
      { id: 'starting', label: app.type === 'game' ? 'Starting the game' : 'Starting the program', note: '', state: 'next' },
    ];
    progress(steps);
    $('.stage__frame', screen)?.remove();
    const frame = document.createElement('iframe');
    frame.className = 'stage__frame'; frame.title = `${app.title}, running`; frame.allow = 'fullscreen; gamepad; autoplay';
    frame.style.opacity = '0';
    const args = app.args && root.dataset.args !== undefined ? `&args=${encodeURIComponent(root.dataset.args)}` : '';
    frame.src = `/browser/index.html?image=/files/${SERVED[app.name]}/${app.needsGpu ? '&probe=0' : ''}${args}`;
    screen.append(frame);
    const tick = setInterval(() => { if (state.name !== 'running' && state.name !== 'stopped' && state.name !== 'crashed') { const n = $('.stage__bar .num', root); if (n) n.textContent = fmtS((performance.now() - state.t0) / 1000); } }, 200);
    const advance = (id) => {
      const i = steps.findIndex((s) => s.id === id);
      steps.forEach((s, k) => { if (k < i) { if (s.state !== 'done') s.note = fmtS((performance.now() - state.t0) / 1000); s.state = 'done'; } else if (k === i) s.state = 'now'; });
      progress(steps);
    };
    const go = () => {
      state.firstFrame = (performance.now() - state.t0) / 1000; clearInterval(tick);
      frame.style.opacity = ''; setTimeout(() => $('.poster', screen)?.setAttribute('hidden', ''), 200);
      running(); frame.focus();
    };
    // the page tells us nothing yet (the messages a player must send: docs/folded.md#store-engineering-asks, as built in docs/player.md); until it does, its
    // console and its text are read, as it is on our own origin
    const watch = setInterval(() => {
      const w = frame.contentWindow; if (!w || w.location.href === 'about:blank' || w.__pisco || !w.document.head) return;
      w.__pisco = true;
      const css = w.document.createElement('style');
      css.textContent = app.needsGpu ? 'body{margin:0;background:#000;overflow:hidden}#status,#out{display:none}#screen{width:100vw;height:100vh;margin:0;object-fit:contain}'
        : 'body{margin:0;padding:14px 16px;background:#0c0c0b;color:#e9e6de}#status{display:none}#out{font:12.5px/1.25 "SF Mono","JetBrains Mono",Menlo,monospace}';
      w.document.head.append(css);
      const log = w.console.log.bind(w.console);
      w.console.log = (...a) => {
        const s = a.join(' ');
        if (s.startsWith('image: ')) advance('compiling');
        if (/^probe frame 0/.test(s)) go();
        const m = s.match(/^pisco exit (-?\d+)/);
        if (m) { clearInterval(tick); const code = +m[1]; if (!state.firstFrame && code === 0) go(); state.ended = (performance.now() - state.t0) / 1000; if (code === 0) stopped(app.needsGpu ? undefined : 0, state.firstFrame ? (performance.now() - state.t0) / 1000 : 0); else crashed(code, lastLine); }
        if (/^storage: saved /.test(s)) toast(`Saved. ${app.title}’s save is kept in this browser.`);
        if (s.trim()) lastLine = s;
        log(...a);
      };
      let lastLine = '';
      w.addEventListener('error', (e) => { lastLine = e.message; });
      // compiling -> starting: the module is compiled once the workers start
      const started = setInterval(() => { if (w.document.getElementById('status')?.textContent === 'running') { clearInterval(started); advance('starting'); } }, 50);
      // a program that prints: the first line is its first frame
      if (!app.needsGpu) { const first = setInterval(() => { const o = w.document.getElementById('out'); if (o && o.textContent.trim().length > 2) { clearInterval(first); go(); } }, 30); }
      // the keyboard: holding Esc for a second gives it back to the page (the player must do this itself, store.md)
      let held = null;
      w.addEventListener('keydown', (e) => { if (e.key === 'Escape' && !e.repeat) held = setTimeout(() => { frame.blur(); $('[data-act="full"]', root)?.focus(); toast('The keyboard is yours again.'); keys(false); }, 900); });
      w.addEventListener('keyup', (e) => { if (e.key === 'Escape') clearTimeout(held); });
      w.addEventListener('focus', () => keys(true)); w.addEventListener('blur', () => keys(false));
    }, 15);
    setTimeout(() => clearInterval(watch), 15000);
  }
  const keys = (has) => { const t = $('[data-keys-text]', root); if (t) t.innerHTML = has ? '<span class="long">The game has the keyboard. Hold <kbd>Esc</kbd> to take it back</span><span class="short">Hold <kbd>Esc</kbd>: keyboard back</span>' : 'Click the game to give it the keyboard'; };

  root.addEventListener('click', (e) => {
    const b = e.target.closest('[data-act]'); if (!b) return;
    const act = b.dataset.act;
    if (act === 'start' || act === 'restart') start();
    if (act === 'stop') { $('.stage__frame', screen)?.remove(); idle(); }
    if (act === 'full') screen.requestFullscreen?.().then(() => $('.stage__frame', screen)?.focus());
    if (act === 'recording') recording();
    if (act === 'transcript') transcript();
    if (act === 'idle') { $('video', screen)?.remove(); idle(); }
    if (act === 'share') { navigator.clipboard?.writeText(location.origin + location.pathname.replace(/[^/]*$/, '') + `app.html?app=${app.name}`).catch(() => {}); toast('Link copied. It opens this app, ready to play.'); }
  });
  document.addEventListener('fullscreenchange', () => { root.toggleAttribute('data-fullscreen', !!document.fullscreenElement); });

  // forced states, for the sheet of states and for screenshots
  const forced = root.dataset.force;
  if (forced) return forceState(forced);
  idle();
  if (autostart) start();
  return { start };

  function forceState(f) {
    state.t0 = performance.now();
    const m = app.measured || {}; const t = m.firstFrame || m.done || 2;
    if (f === 'idle') return idle();
    if (f === 'unsupported') return unsupported(app.needsGpu ? 'gpu' : 'isolation');
    if (f === 'recording') return recording();
    const at = (k) => `${(t * k).toFixed(1)} s`;
    if (f === 'fetching') { state.t0 -= 600; return progress([{ id: 'fetching', label: `Getting ${app.title}`, note: size, state: 'now' }, { id: 'compiling', label: 'Preparing its code for this computer', state: 'next' }, { id: 'starting', label: 'Starting the game', state: 'next' }]); }
    if (f === 'compiling') { state.t0 -= 1000; return progress([{ id: 'fetching', label: `Got ${app.title}, ${size}`, note: at(0.39), state: 'done' }, { id: 'compiling', label: 'Preparing its code for this computer', state: 'now' }, { id: 'starting', label: 'Starting the game', state: 'next' }]); }
    if (f === 'starting') { state.t0 -= 1900; return progress([{ id: 'fetching', label: `Got ${app.title}, ${size}`, note: at(0.39), state: 'done' }, { id: 'compiling', label: 'Prepared its code', note: at(0.72), state: 'done' }, { id: 'starting', label: 'Starting the game', state: 'now' }]); }
    if (f === 'running' || f === 'fullscreen' || f === 'saved') {
      state.firstFrame = t; running(); keys(true);
      if (f === 'saved') screen.insertAdjacentHTML('beforeend', `<div class="toast player-layer" style="position:absolute;z-index:4;bottom:1rem;left:50%;translate:-50% 0">Saved. ${esc(app.title)}’s save is kept in this browser.</div>`);
      if (f === 'fullscreen') screen.insertAdjacentHTML('beforeend', `<div class="player-layer fs-hint">Full screen. Hold <kbd>Esc</kbd> to leave it.</div>`);
      return;
    }
    if (f === 'stopped') return stopped(undefined, 252);
    if (f === 'crashed') return crashed(1, 'pisco: d3d12: CreateCommittedResource: a heap of type 4 is not imitated yet', 41.6);
  }
}

// a stage's markup: the poster under, the player's layers over it, its bar below
export const stage = (app, { force, standin } = {}) => `<section class="stage" aria-label="${esc(app.title)}"${force ? ` data-force="${force}"` : ''}${app.args ? ` data-args="${esc(app.args)}"` : ''}>
  <div class="stage__screen">${poster(app, { standin })}</div><div class="stage__bar"></div></section>`;

// ---- FileDrop: a file is recognised by its sha256, computed here; nothing is sent anywhere ----
export async function sha256(file, onProgress) {
  // read in pieces so a large installer shows progress; SubtleCrypto has no streaming digest, so this mock hashes
  // the whole buffer at the end (the store would use a streaming hash in a worker: store.md)
  const parts = []; let read = 0; const reader = file.stream().getReader();
  for (;;) { const { done, value } = await reader.read(); if (done) break; parts.push(value); read += value.length; onProgress?.(read / file.size); }
  const buf = new Uint8Array(read); let at = 0; for (const p of parts) { buf.set(p, at); at += p.length; }
  const d = await crypto.subtle.digest('SHA-256', buf);
  return [...new Uint8Array(d)].map((b) => b.toString(16).padStart(2, '0')).join('');
}
export function knownFile(hex, name, size) {
  for (const a of APPS) {
    const i = a.input; if (!i) continue;
    if (i.sha256 && i.sha256 === hex) return { app: a, exact: true };
  }
  // same name, other file: say so plainly
  for (const a of APPS) { const i = a.input; if (i?.file && name && i.file.toLowerCase() === name.toLowerCase()) return { app: a, exact: false, size }; }
  return null;
}
export { APPS, SYSTEMS, KINDS, LEVELS, byName, mb, esc };
export { buildTime } from './data.js';
