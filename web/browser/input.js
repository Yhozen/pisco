// SPDX-License-Identifier: GPL-2.0-or-later
// The keyboard and the mouse as an app reads them, for whoever has them: the page (main.js) and the native host's window
// (web/gpu/window.mjs). A key is KeyboardEvent.code's name; a mouse button is MouseEvent.button's number.

// DirectInput's scan codes (DIK_*)
export const DIK = { Escape: 0x01, Minus: 0x0C, Equal: 0x0D, Backspace: 0x0E, Tab: 0x0F, BracketLeft: 0x1A, BracketRight: 0x1B, Enter: 0x1C, ControlLeft: 0x1D,
  Semicolon: 0x27, Quote: 0x28, Backquote: 0x29, ShiftLeft: 0x2A, Backslash: 0x2B, Comma: 0x33, Period: 0x34, Slash: 0x35, ShiftRight: 0x36,
  NumpadMultiply: 0x37, AltLeft: 0x38, Space: 0x39, CapsLock: 0x3A, NumLock: 0x45, ScrollLock: 0x46, Numpad7: 0x47, Numpad8: 0x48, Numpad9: 0x49,
  NumpadSubtract: 0x4A, Numpad4: 0x4B, Numpad5: 0x4C, Numpad6: 0x4D, NumpadAdd: 0x4E, Numpad1: 0x4F, Numpad2: 0x50, Numpad3: 0x51, Numpad0: 0x52,
  NumpadDecimal: 0x53, IntlBackslash: 0x56, F11: 0x57, F12: 0x58, NumpadEnter: 0x9C, ControlRight: 0x9D, NumpadDivide: 0xB5, PrintScreen: 0xB7,
  AltRight: 0xB8, Pause: 0xC5, Home: 0xC7, ArrowUp: 0xC8, PageUp: 0xC9, ArrowLeft: 0xCB, ArrowRight: 0xCD, End: 0xCF, ArrowDown: 0xD0,
  PageDown: 0xD1, Insert: 0xD2, Delete: 0xD3, MetaLeft: 0xDB, MetaRight: 0xDC, ContextMenu: 0xDD };
'1234567890'.split('').forEach((d, i) => { DIK[`Digit${d}`] = 0x02 + i; });
for (const [row, first] of [['QWERTYUIOP', 0x10], ['ASDFGHJKL', 0x1E], ['ZXCVBNM', 0x2C]]) row.split('').forEach((k, i) => { DIK[`Key${k}`] = first + i; });
for (let i = 1; i <= 10; i++) DIK[`F${i}`] = 0x3A + i;

// The event ring of a Windows app at `addr` of its memory (rt/input.c has the ring)
export function eventRing(memory, addr) {
  const i32 = new Int32Array(memory.buffer, addr, 4 + 4 * 512), cap = i32[2], held = new Set(), buttons = new Set();
  const push = (kind, a, b) => {
    const w = Atomics.load(i32, 0); if (w - Atomics.load(i32, 1) >= cap) return false;   // the app has not read for a while: dropped
    const at = 4 + 4 * (w % cap); i32[at] = kind; i32[at + 1] = a; i32[at + 2] = b; Atomics.store(i32, 0, w + 1); return true;
  };
  const BUTTON = { 0: 0, 1: 2, 2: 1, 3: 3, 4: 4 };   // the browser's left, middle, right, back, forward -> DirectInput's 0 left, 1 right, 2 middle
  const ring = {
    // (each key and button held, so that it is released once: by its own release, or when the app loses them all)
    key(code, down) { const scan = DIK[code]; if (!scan || held.has(code) === down) return false; if (down) held.add(code); else held.delete(code); push(1, scan, down ? 1 : 0); return true; },
    button(n, down) { const b = BUTTON[n] ?? 0; if (buttons.has(b) === down) return; if (down) buttons.add(b); else buttons.delete(b); push(3, b, down ? 1 : 0); },
    move(dx, dy) { if (dx || dy) push(2, dx, dy); },
    wheel(notches) { push(4, 120 * notches, 0); },
    releaseButtons() { for (const b of [...buttons]) { buttons.delete(b); push(3, b, 0); } },
    releaseAll() { for (const code of [...held]) ring.key(code, false); ring.releaseButtons(); },
    // the person closed the app's window (the page has no such thing: its tab goes)
    close() { return push(5, 0, 0); },
    // the system's pointer the app shows, or null: where in the picture, 0 to 1 each way (its word 3)
    pointer() { const p = Atomics.load(i32, 3) >>> 0; return p ? [(p & 16383) / 16384, (p >>> 14 & 16383) / 16384] : null; },
  };
  return ring;
}
