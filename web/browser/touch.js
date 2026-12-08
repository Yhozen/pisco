// SPDX-License-Identifier: GPL-2.0-or-later
// Touch controls: the app's gamepad drawn over the picture, for a device with a touchscreen and no gamepad.
// Experimental (docs/player.md#touch, docs/spec/catalogue.md#touch). The page around says which controls the app
// uses (&touch=left-stick:Move,b:Fire,...: its listing's [touch] pad), and main.js loads this file only then. What
// is touched is given to the app as the first gamepad's state, in the Gamepad API's standard mapping: the app's
// runtime reads it as it reads a real one, and a real one, when connected, takes its place.
// Where each control is drawn is this file's choice, not the listing's.

// the standard mapping's buttons (https://w3c.github.io/gamepad/#remapping), and the two sticks' first axes
export const BUTTONS = { a: 0, b: 1, x: 2, y: 3, lb: 4, rb: 5, lt: 6, rt: 7, view: 8, menu: 9, l3: 10, r3: 11 };
export const STICKS = { 'left-stick': 0, 'right-stick': 2 };
const DPAD = { up: 12, down: 13, left: 14, right: 15 };
export const CONTROLS = [...Object.keys(STICKS), 'dpad', ...Object.keys(BUTTONS)];

// "left-stick:Move,b:Fire,menu" -> [{ control, label }]; a control it does not know, or one given twice, is left
// out and said
export function parseTouch(text, log = () => {}) {
  const out = [];
  for (const part of String(text || '').split(',').map((s) => s.trim()).filter(Boolean)) {
    const at = part.indexOf(':'), control = (at < 0 ? part : part.slice(0, at)).trim(), label = at < 0 ? '' : part.slice(at + 1).trim();
    if (!CONTROLS.includes(control)) { log(`touch: ${control} is not a control (${CONTROLS.join(', ')})`); continue; }
    if (out.some((c) => c.control === control)) { log(`touch: ${control} is given twice`); continue; }
    out.push({ control, label: label.slice(0, 12) });
  }
  return out;
}

const CSS = `
.pisco-touch{position:fixed;inset:0;z-index:20;pointer-events:none;display:none;font:600 13px/1 system-ui,sans-serif;color:#fff;
  --b:clamp(48px,15vmin,72px);--s:clamp(104px,32vmin,150px);--g:clamp(6px,2vmin,12px);--edge:max(10px,env(safe-area-inset-bottom))}
.pisco-touch.shown{display:block}
.pisco-touch *{box-sizing:border-box;-webkit-user-select:none;user-select:none;-webkit-touch-callout:none;-webkit-tap-highlight-color:transparent}
.pisco-touch .side{position:absolute;bottom:var(--edge);display:flex;flex-direction:column;gap:var(--g)}
.pisco-touch .side.l{left:max(10px,env(safe-area-inset-left));align-items:flex-start}
.pisco-touch .side.r{right:max(10px,env(safe-area-inset-right));align-items:flex-end}
.pisco-touch .mid{position:absolute;top:max(8px,env(safe-area-inset-top));left:50%;transform:translateX(-50%);display:flex;gap:var(--g)}
.pisco-touch .row{display:flex;gap:var(--g)}
.pisco-touch .c{pointer-events:auto;touch-action:none;position:relative;display:grid;place-items:center;border-radius:50%;
  background:rgba(255,255,255,.14);border:2px solid rgba(255,255,255,.5);text-shadow:0 1px 2px #000}
.pisco-touch .c.on{background:rgba(255,255,255,.42)}
.pisco-touch .btn{width:var(--b);height:var(--b)}
.pisco-touch .pill{width:auto;min-width:calc(var(--b)*.9);height:calc(var(--b)*.5);padding:0 .8em;border-radius:99px;font-size:11px}
.pisco-touch .face{display:grid;grid-template-columns:repeat(3,var(--b));grid-template-rows:repeat(3,var(--b));gap:0}
.pisco-touch .face.two{grid-template-rows:repeat(2,var(--b))}
.pisco-touch .stick{width:var(--s);height:var(--s)}
.pisco-touch .stick .knob{position:absolute;left:50%;top:50%;width:44%;height:44%;margin:-22% 0 0 -22%;border-radius:50%;
  background:rgba(255,255,255,.5);border:2px solid rgba(255,255,255,.8);pointer-events:none}
.pisco-touch .stick .name{position:absolute;bottom:6%;left:0;right:0;text-align:center;font-size:10px;opacity:.75;pointer-events:none}
.pisco-touch .dpad{width:var(--s);height:var(--s);border-radius:18%}
.pisco-touch .dpad i{position:absolute;inset:38%;background:rgba(255,255,255,.5);border-radius:20%;pointer-events:none;
  transition:transform .04s}
body.pisco-touching{overscroll-behavior:none;-webkit-user-select:none;user-select:none;-webkit-touch-callout:none;touch-action:manipulation}
body.pisco-touching #screen{touch-action:none}
body.pisco-touching:not(.embed):not(.text){margin:0}
body.pisco-touching:not(.embed):not(.text) #screen{width:100vw;height:auto;max-height:100vh;object-fit:contain;margin:0}
body.pisco-touching:not(.embed) #status,body.pisco-touching:not(.embed) #out{margin-left:10px;margin-right:10px}
body.pisco-touching.embed,body.pisco-touching.embed #stage,body.pisco-touching.embed #screen{height:100dvh}
body.pisco-touching:not(.embed):not(.text) #screen{max-height:100dvh}
@media (orientation:portrait){body.pisco-touching.embed #screen{object-position:50% 0}}
`;

// The controls of `text`, drawn in the page. Returns { pad(), giveWay(real), shown(), element }:
//   pad()        the state as a Gamepad (buttons[i].pressed and .value, axes), or null while the controls are not shown
//   giveWay(real)  a real gamepad is connected (or no longer): the controls are hidden while one is
// They are shown on a device whose pointer is a finger (any-pointer: coarse), or from the first touch.
export function touchPad(text, { log = () => {}, parent = document.body } = {}) {
  const controls = parseTouch(text, log);
  if (!controls.length) return null;
  const buttons = Array.from({ length: 17 }, () => ({ pressed: false, value: 0 })), axes = [0, 0, 0, 0];
  const el = (tag, cls, into) => { const e = document.createElement(tag); e.className = cls; into?.append(e); return e; };
  if (!document.getElementById('pisco-touch-css')) { const s = el('style', '', document.head); s.id = 'pisco-touch-css'; s.textContent = CSS; }
  const root = el('div', 'pisco-touch', parent), left = el('div', 'side l', root), right = el('div', 'side r', root), mid = el('div', 'mid', root);
  const has = (c) => controls.find((x) => x.control === c);
  const set = (i, down) => { buttons[i].pressed = down; buttons[i].value = down ? 1 : 0; };
  // one finger a control: the pointer that pressed it is the one that releases it. A browser may take a finger away
  // without saying so (a system gesture at the screen's edge): the next press on the control takes its place, and
  // when no finger is left on the glass every control is at rest (below)
  const holds = [];
  const hold = (e, onDown, onMove, onUp) => {
    let id = null;
    const rest = () => { if (id === null) return; id = null; e.classList.remove('on'); onUp(); };
    e.addEventListener('pointerdown', (ev) => { rest(); id = ev.pointerId; try { e.setPointerCapture(id); } catch {} e.classList.add('on'); onDown(ev); ev.preventDefault(); });
    e.addEventListener('pointermove', (ev) => { if (ev.pointerId === id) { onMove?.(ev); ev.preventDefault(); } });
    for (const t of ['pointerup', 'pointercancel', 'lostpointercapture']) e.addEventListener(t, (ev) => { if (ev.pointerId === id) rest(); });
    e.addEventListener('contextmenu', (ev) => ev.preventDefault());
    holds.push(rest);
  };
  const button = (c, into, cls = 'btn') => {
    const e = el('div', `c ${cls}`, into), i = BUTTONS[c.control];
    e.textContent = c.label || c.control.toUpperCase(); e.setAttribute('role', 'button'); e.setAttribute('aria-label', c.label || c.control); e.dataset.control = c.control;
    hold(e, () => set(i, true), null, () => set(i, false));
    return e;
  };
  const stick = (c, into) => {
    const e = el('div', 'c stick', into), knob = el('div', 'knob', e), at = STICKS[c.control];
    if (c.label) el('div', 'name', e).textContent = c.label;
    e.setAttribute('aria-label', c.label || c.control); e.dataset.control = c.control;
    // the finger's place from the stick's middle, as -1..1 on each axis (down and right positive, as the Gamepad API's)
    const move = (ev) => {
      const r = e.getBoundingClientRect(), R = r.width / 2; let x = (ev.clientX - r.left - R) / (R * 0.7), y = (ev.clientY - r.top - R) / (R * 0.7);
      const m = Math.hypot(x, y); if (m > 1) { x /= m; y /= m; }
      axes[at] = x; axes[at + 1] = y; knob.style.transform = `translate(${x * 60}%,${y * 60}%)`;
    };
    hold(e, move, move, () => { axes[at] = axes[at + 1] = 0; knob.style.transform = ''; });
  };
  const dpad = (c, into) => {
    const e = el('div', 'c dpad', into), mark = el('i', '', e);
    e.setAttribute('aria-label', c.label || 'directions'); e.dataset.control = 'dpad';
    const clear = () => { for (const i of Object.values(DPAD)) set(i, false); mark.style.transform = ''; };
    const move = (ev) => {
      const r = e.getBoundingClientRect(), x = (ev.clientX - r.left) / r.width - 0.5, y = (ev.clientY - r.top) / r.height - 0.5;
      clear(); if (Math.hypot(x, y) < 0.12) return;
      // eight ways: an axis counts when it is at least half the other
      const ax = Math.abs(x), ay = Math.abs(y);
      if (ax >= ay / 2) set(x < 0 ? DPAD.left : DPAD.right, true);
      if (ay >= ax / 2) set(y < 0 ? DPAD.up : DPAD.down, true);
      mark.style.transform = `translate(${(buttons[DPAD.right].pressed - buttons[DPAD.left].pressed) * 80}%,${(buttons[DPAD.down].pressed - buttons[DPAD.up].pressed) * 80}%)`;
    };
    hold(e, move, move, clear);
  };
  // the left hand: the shoulder buttons, the directions, the stick; the right: its shoulders, the four buttons where
  // a gamepad has them (Y above, X left, B right, A below), the stick; at the top, between them, View and Menu
  const shoulders = (side, names) => { const cs = names.map(has).filter(Boolean); if (cs.length) { const row = el('div', 'row', side); for (const c of cs) button(c, row, 'btn pill'); } };
  shoulders(left, ['lt', 'lb']); shoulders(right, ['rb', 'rt']);
  if (has('dpad')) dpad(has('dpad'), left);
  if (has('left-stick')) stick(has('left-stick'), left);
  const face = ['a', 'b', 'x', 'y'].map(has).filter(Boolean);
  if (face.length) {
    const grid = el('div', `face${has('y') ? '' : ' two'}`, right), top = has('y') ? 0 : -1;   // (without Y, no empty row above)
    const place = { y: [1, 2], x: [2, 1], b: [2, 3], a: [3, 2] };
    for (const c of face) { const b = button(c, grid), [row, col] = place[c.control]; b.style.gridRow = String(row + top); b.style.gridColumn = String(col); }
  }
  if (has('right-stick')) stick(has('right-stick'), right);
  for (const n of ['l3', 'r3']) if (has(n)) button(has(n), n === 'l3' ? left : right, 'btn pill');
  for (const n of ['view', 'menu']) if (has(n)) button(has(n), mid, 'btn pill');

  let coarse = matchMedia('(any-pointer: coarse)').matches, real = false, shown = false;
  const release = () => { for (const rest of holds) rest(); for (const b of buttons) { b.pressed = false; b.value = 0; } axes.fill(0); };
  const update = () => {
    const want = coarse && !real; if (want === shown) return;
    shown = want; root.classList.toggle('shown', shown); document.body.classList.toggle('pisco-touching', shown);
    if (!shown) release();
  };
  // a finger on a device that did not say it has a touchscreen (a laptop's): the controls come at the first touch
  addEventListener('pointerdown', (ev) => { if (ev.pointerType === 'touch' && !coarse) { coarse = true; update(); } }, true);
  addEventListener('blur', release);
  document.addEventListener('visibilitychange', () => { if (document.hidden) release(); });
  for (const t of ['touchend', 'touchcancel']) addEventListener(t, (ev) => { if (!ev.touches.length) release(); }, true);
  update();
  return {
    element: root, shown: () => shown,
    giveWay(isReal) { if (real !== !!isReal) { real = !!isReal; update(); } },
    pad: () => (shown ? { connected: true, id: 'pisco touch', mapping: 'standard', buttons, axes } : null),
  };
}
