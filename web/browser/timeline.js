// SPDX-License-Identifier: GPL-2.0-or-later
// The timeline (web/browser/state.js): every snapshot of the file along the bottom of the page, oldest on the left, each
// branch's tip a dot of its colour. Dragging the handle shows the console as it was at each snapshot (the screen kept
// with it); letting go goes on from there. "Fork into a new tab" goes on from the snapshot under the handle in a new
// tab, on a branch of its own, while this one goes on as it was.
import { el, when } from './ui.js';

const css = `.pisco-ui.tl{position:fixed;left:0;right:0;bottom:0;height:3.4em;background:#15151cf0;border-top:1px solid #334;display:flex;align-items:center;gap:.8em;padding:0 .8em;font:12px system-ui,sans-serif;color:#aab;z-index:12}
.pisco-ui.tl .track{position:relative;flex:1;height:2.4em}.pisco-ui.tl input{position:absolute;left:0;right:0;top:.9em;width:100%;margin:0;accent-color:#6c8}
.pisco-ui.tl .tick{position:absolute;top:.25em;width:2px;height:.6em;border-radius:1px;transform:translateX(-1px)}.pisco-ui.tl .tip{position:absolute;top:0;width:.7em;height:.7em;border-radius:50%;transform:translateX(-.35em);cursor:pointer}
.pisco-ui.tl .label{min-width:15em;white-space:nowrap}.pisco-ui.tl .label b{color:#fff}
.pisco-ui.pv{position:fixed;left:0;right:0;top:0;bottom:3.4em;margin:0;padding:1em;background:#111e;color:#cdd;font:14px/1.2 monospace;white-space:pre;overflow:hidden;z-index:11;border-bottom:2px solid #6c8}
.pisco-ui.pv .badge{position:fixed;left:1em;bottom:4.2em;background:#2a4a35;color:#dfd;padding:.2em .6em;border-radius:4px;font:12px system-ui}
body.text #out{padding-bottom:4em}`;
const COLOURS = ['#6c8', '#6af', '#fc6', '#f6c', '#c9f', '#f86', '#5dd'];
// the console's text as a terminal shows its last rows: escapes left out, carriage returns and backspaces applied
const screenText = (raw, rows = 40) => {
  const lines = [];
  for (const l of raw.replace(/\x1b\[[0-9;:?<=>]*[ -\/]*[@-~]|\x1b\][^\x07\x1b]*(?:\x07|\x1b\\)|\x1b[()][0-9A-Za-z]|\x1b[@-Z\\^_`a-z{|}~78=>]/g, '').split('\n')) {
    let line = ''; for (const part of l.split('\r')) line = part + line.slice(part.length);
    while (/[^\b]\b/.test(line)) line = line.replace(/[^\b]\b/, ''); lines.push(line.replace(/\b/g, ''));
  }
  return lines.slice(-rows).join('\n');
};

export function startTimeline({ goTo, forkTab, manifest, say, q }) {
  if (q.get('timeline') === '0') return { update() {} };
  document.head.append(el('style', { textContent: css }));
  const label = el('div', { className: 'label', textContent: 'no snapshot yet' }), track = el('div', { className: 'track' });
  const range = el('input', { type: 'range', min: 0, max: 0, value: 0, step: 1, disabled: true });
  const fork = el('button', { textContent: 'Fork into a new tab', title: 'the snapshot under the handle, in a new tab, on a branch of its own', disabled: true });
  const bar = el('div', { className: 'pisco-ui tl' }, label, track, fork); document.body.append(bar);
  let list = [], current = null, preview = null, colour = new Map(), dragging = false;
  const cache = new Map(), screenOf = (id) => { if (!cache.has(id)) cache.set(id, manifest(id).then((m) => m?.screen || '')); return cache.get(id); };
  const at = () => list[+range.value];
  const describe = (s, prefix = '') => { label.replaceChildren(prefix, el('b', { textContent: when(s.created) }), ` ${s.host}${s.id === current ? ' · now' : ''} · ${+range.value + 1}/${list.length}`); };
  const show = async (s) => {
    const text = screenText(await screenOf(s.id)); if (at() !== s) return;
    if (!preview) { preview = el('pre', { className: 'pisco-ui pv' }); document.body.append(preview); }
    preview.replaceChildren(text, el('span', { className: 'badge', textContent: `as it was at ${when(s.created)}: let go to go on from here` }));
  };
  const unshow = () => { preview?.remove(); preview = null; };
  range.oninput = () => { dragging = true; const s = at(); if (!s) return; describe(s, s.id === current ? '' : '◀ '); if (s.id === current) unshow(); else show(s).catch(() => {}); };
  range.onchange = () => { dragging = false; const s = at(); if (!s || s.id === current) { unshow(); return; } say(`going back to ${when(s.created)} (${s.id})`); goTo(s.id).catch((e) => say(e.message, 'bad')); };
  fork.onclick = (e) => { e.currentTarget.blur(); const s = at(); if (s) forkTab(s.id).catch((e) => say(e.message, 'bad')); };
  return {
    update(snapshots, branches, cur) {
      list = snapshots; current = cur; window.piscoTimeline = { list, current };   // (for scripts: tools, recordings)
      // each branch a colour: a snapshot takes the colour of the newest branch that goes through it
      colour = new Map(); const byId = new Map(list.map((s) => [s.id, s]));
      branches.slice().reverse().forEach((b, i) => { const c = COLOURS[(branches.length - 1 - i) % COLOURS.length]; for (let x = byId.get(b.id); x; x = byId.get(x.parent)) colour.set(x.id, c); });
      const n = list.length, pos = (i) => (n > 1 ? `calc(${i / (n - 1)} * (100% - 16px) + 8px)` : '8px');
      track.replaceChildren(range, ...list.map((s, i) => el('div', { className: 'tick', style: `left:${pos(i)};background:${colour.get(s.id) || '#556'}${s.note === 'auto' ? ';opacity:.55' : ''}` })),
        ...branches.map((b) => { const i = list.findIndex((s) => s.id === b.id); return el('div', { className: 'tip', title: `a branch: ${when(b.created)} by ${b.host}${b.devices?.length ? `, head of ${b.devices.join(', ')}` : ''}: click to go on from it`,
          style: `left:${pos(i)};background:${colour.get(b.id)}`, onclick: () => { range.value = i; range.onchange(); } }); }));
      range.max = Math.max(0, n - 1); range.disabled = fork.disabled = !n;
      if (!dragging) { const i = list.findIndex((s) => s.id === cur); range.value = i >= 0 ? i : n - 1; if (n) describe(list[+range.value]); unshow(); }
    },
  };
}
