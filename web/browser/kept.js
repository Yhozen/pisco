// SPDX-License-Identifier: GPL-2.0-or-later
// What the app writes, stored in the order it comes (main.js: OPFS, or the state file of &state=), and a store that
// fails told to the player: the app itself does not wait for the host and is not told (docs/spec/platforms/windows.md,
// What is kept), so a save lost because the disk is full would be lost in silence.
//
// keeper({ store, notice, log, later }) -> { put(m), settled() }
//   m        { save: { name, data } } or { remove: name }, as the workers send them
//   store    async (m): stores it, or throws
//   notice   (text or null): the line for the player. Said at the first failure in a row, taken back when every file
//            that failed is stored
//   later    (fn): calls fn a little later (20 s by default)
// A file that was not stored is kept here, in its newest form, and tried again before the next thing the app writes
// or removes, and once by itself a little later. A file the app has written again or removed since is not.
export function keeper({ store, notice, log, later = (fn) => setTimeout(fn, 20000) }) {
  const failed = new Map();   // name -> its message
  let queue = Promise.resolve(), waits = false, said = null;
  const why = (e) => (e?.name === 'QuotaExceededError' ? 'the browser\'s storage is full' : e?.message || String(e));
  const say = (text) => { if (text !== said) notice(said = text); };
  async function one(m) {
    try { await store(m); if (m.save) failed.delete(m.save.name); } catch (e) {
      log(`storage: ${m.save ? `${m.save.name} (${m.save.data.length} bytes) is not kept` : `${m.remove} is not removed`}: ${why(e)}`);
      if (m.save) { failed.set(m.save.name, m); say(`The last save could not be kept: ${why(e)}.`); }
    }
  }
  async function again() {
    for (const m of [...failed.values()]) await one(m);
    if (!failed.size) say(null);
  }
  return {
    put(m) {
      queue = queue.then(async () => {
        failed.delete(m.save ? m.save.name : m.remove);   // (this message is newer)
        if (m.save) { await again(); await one(m); } else { await one(m); await again(); }   // (a file removed makes room first)
        if (failed.size && !waits) { waits = true; later(() => { waits = false; queue = queue.then(again); }); }
      });
    },
    settled: () => queue,
  };
}

// The line itself: over the picture's top edge, never under the pointer. A popover lies in the browser's top layer, so
// it is seen in full screen too; an element that goes full screen later is put above it, so it is shown again then
export function noticeLine(document) {
  const line = document.createElement('p');
  line.id = 'notice'; line.setAttribute('role', 'status'); line.popover = 'manual'; document.body.append(line);
  const show = () => { if (!line.textContent) return; if (line.matches(':popover-open')) line.hidePopover(); line.showPopover(); };
  document.addEventListener('fullscreenchange', show);
  return (text) => {
    if (text === null) { line.textContent = ''; if (line.matches(':popover-open')) line.hidePopover(); return; }
    if (line.textContent === text) return;
    line.textContent = text; show();
  };
}
