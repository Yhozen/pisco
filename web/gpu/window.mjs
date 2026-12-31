// SPDX-License-Identifier: GPL-2.0-or-later
// The native host's window (SW_WINDOW, docs/native-host.md): the page's canvas, keyboard, mouse and sound for an app
// under Node. crates/native-gpu/src/window.rs and sound.rs are the other half; run-node.mjs opens it before the app
// starts, and hands it the app's rings as the app opens them.
import { eventRing } from '../browser/input.js';
import { HiddenCanvas } from './native.mjs';

const LOOK = 4;   // (ms between two looks for the window's events, on a Mac)

// SW_WINDOW=full, or <width>x<height> in the screen's pixels
export function windowSize(text) {
  if (text === 'full' || text === '1') return {};
  const m = /^(\d+)x(\d+)$/.exec(text); if (!m) throw new Error(`SW_WINDOW=${text}: full, or <width>x<height>`);
  return { width: +m[1], height: +m[2] };
}
// `gpu`: native.mjs's, its adapter asked for already. `ended`: what to do when the person closed the window and the app has not gone by itself
export function openWindow({ gpu, size, title, log, ended }) {
  const native = gpu.native, about = JSON.parse(native.windowOpen(JSON.stringify({ title, ...size })));
  const canvas = new HiddenCanvas(about.width, about.height); let ring = null, memory = null, sounds = false, shows = null, closing = null;
  const w = {
    canvas, screen: about.screen, hz: about.hz, get shown() { return native.windowShown(); },
    // (a debug run: when each frame since the last call was shown, in ms from the first call; and the sound given, and what of it was silence for want of frames, in ms)
    times: () => native.windowTimes(), sound: () => { const [given, silent] = native.soundTold(); return { given: Math.round(given / 48), silent: Math.round(silent / 48) }; },
    // the size a frame of w x h is drawn at: the largest of its shape in the window (the page's object-fit: contain)
    fit(fw, fh) {
      if (!(about.width > 0) || !(about.height > 0)) return null;
      const k = Math.min(about.width / fw, about.height / fh); return [Math.max(1, Math.round(fw * k)), Math.max(1, Math.round(fh * k))];
    },
    // the frame just drawn into the canvas, into the window
    present() {
      const t = canvas.context?.texture; if (!t) return;
      const p = ring?.pointer(); native.windowShow(t.id, p?.[0] ?? 0, p?.[1] ?? 0, p ? Math.max(1, about.height / 1080) : 0);
    },
    // the app's rings, by what the app opened: { events: address }, { sound: address }
    opened(m, mem) {
      memory = mem;
      if (m.events) ring = eventRing(memory, m.events);
      if (m.sound && !sounds) { sounds = true; const u32 = new Uint32Array(memory.buffer, m.sound, 16); native.soundOpen(new Uint8Array(memory.buffer, m.sound, 64 + 8 * u32[2])); }
    },
    summary() { const [given, silent] = native.soundTold(); return `window: ${w.shown} frames shown${shows ? ` (${shows})` : ''}${given ? `; sound: ${(given / 48000).toFixed(1)} s, ${(silent / 48).toFixed(0)} ms of it silence for want of frames` : ''}`; },
  };
  const on = {
    size: (e) => { about.width = e.width; about.height = e.height; },
    shows: (e) => { shows = `${e.format}, ${e.mode}`; },
    key: (e) => ring?.key(e.code, e.down), button: (e) => ring?.button(e.button, e.down), move: (e) => ring?.move(e.dx, e.dy), wheel: (e) => ring?.wheel(e.notches),
    taken: (e) => { if (!e.on) ring?.releaseButtons(); }, focus: (e) => { if (!e.on) ring?.releaseAll(); },
    // the app is told, as Windows tells it, and ends by itself (a game keeps its settings then); one that does not in
    // five seconds, or is told a second time, is ended
    close: () => { if (closing || !ring?.close()) return ended(); closing = setTimeout(ended, 5000); },
  };
  // (a Mac tells of a window on the process's first thread only, which is this one: it looks between its own jobs)
  if (process.platform === 'darwin') setInterval(() => native.windowLook(), LOOK).unref();
  gpu.heard = (e) => { if (e.what === 'sound') log(`sound: ${e.text}`); else on[e.kind]?.(e); };
  return w;
}
