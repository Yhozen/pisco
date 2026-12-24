// SPDX-License-Identifier: GPL-2.0-or-later
// Reading ahead: a file that an app reads a little at a time (a video, music) has its next pieces fetched before the
// app gets to them. Prey's television is a film of 100 s in 10 pieces of 1 MiB: each stopped the game for a round trip,
// in the middle of a frame. The app's thread never gets to a fetch's answer (it does not return to its event loop), so
// it asks (aheadOfReads, in worker.js) and the page fetches (fetchAhead, in main.js), into memory the two share.
//
// Which reads: one that starts where another ended (by place, not by file: an archive has several read at once), PAUSE
// ms or more after it. That is something played. A file being loaded is read without a pause: the app would wait for
// the same bytes, and what is after them is a guess. Asked for: as much as was read in a row, from 1 piece to AHEAD.
//
// The page fetches one piece at a time, of all that is asked for: a browser sends one request for a URL at a time, and
// a read that the app waits for is so behind one piece at most.
const AHEAD = 4, PAUSE = 10, ROWS = 16, ROOM = 16;   // (ROOM: pieces asked for and not read yet, at most, a thread)
// a piece's state. The page alone writes the bytes, between COMING and what follows it
const ASKED = 0, HERE = 1, NONE = 2, LEFT = 3, COMING = 4;   // NONE: not to be had; LEFT: not wanted any more

// The app's thread: `post` sends the page a list of pieces.
export function aheadOfReads(post, PIECE) {
  const early = new Map(), rows = new Map(), spare = [];   // spare: buffers to use again (a browser frees shared memory late)
  const leave = (k) => {
    const e = early.get(k); if (!e) return;
    early.delete(k); if (Atomics.compareExchange(e.state, 0, ASKED, LEFT) !== COMING) spare.push(e.bytes.buffer);
  };
  // whether the page is at piece k, or done with it. One that it has not begun is this thread's to ask for again
  const coming = (k) => {
    const e = early.get(k); if (!e) return false;
    if (Atomics.compareExchange(e.state, 0, ASKED, LEFT) !== ASKED) return true;
    early.delete(k); spare.push(e.bytes.buffer); return false;
  };
  // piece k, waited for when it is on its way. null: ask for it, which also says why it is not to be had
  const take = (k) => {
    if (!coming(k)) return null;
    const e = early.get(k); early.delete(k);
    Atomics.wait(e.state, 0, COMING, 20000);
    const state = Atomics.load(e.state, 0); if (state === COMING) return null;
    const part = state === HERE ? e.bytes.slice() : null;   // (a copy of its own, not shared)
    spare.push(e.bytes.buffer); return part;
  };
  // after a read of [from, end) of a file: `began`, when it started (performance.now()); `has`, whether the thread has
  // a piece; `hashes`, of the file's pieces, or null. An OPFS file (a blob URL) is on this machine: not read ahead
  const after = (name, url, from, end, size, hashes, has, began) => {
    const was = `${from} ${name}`, now = `${end} ${name}`, row = rows.get(was) ?? { bytes: 0, at: Infinity, mine: [] }, paused = began - row.at >= PAUSE;
    rows.delete(was);
    const other = rows.get(now); if (other) { row.mine.push(...other.mine); rows.delete(now); }
    row.bytes += end - from; row.at = performance.now(); rows.set(now, row);
    if (rows.size > ROWS) { const [k, old] = rows.entries().next().value; rows.delete(k); old.mine.forEach(leave); }
    if (!paused) return;
    const to = Math.min(size, end + Math.min(Math.max(row.bytes, PIECE), AHEAD * PIECE)), list = []; let u = null;
    for (let i = Math.floor((end - 1) / PIECE) + 1; i * PIECE < to && early.size < ROOM; i++) {
      const k = `${i} ${name}`; if (has(k) || early.has(k)) continue;
      if (hashes && !hashes[i]) break;   // (nothing to check it against: the read refuses it)
      u ??= url(); if (!u || u.startsWith('blob:')) return;
      const e = { url: new URL(u, location.href).href, from: i * PIECE, size, hash: hashes?.[i] ?? null, state: new Int32Array(new SharedArrayBuffer(4)),
        bytes: new Uint8Array(spare.pop() ?? new SharedArrayBuffer(PIECE), 0, Math.min(PIECE, size - i * PIECE)) };
      early.set(k, e); list.push(e);
    }
    if (list.length) { row.mine = row.mine.filter((k) => early.has(k)); for (const e of list) row.mine.push(`${e.from / PIECE} ${name}`); post(list); }
  };
  return { coming, take, after };
}

// The page: a function that takes the lists. `counted` is told of the bytes that came.
export function fetchAhead(counted) {
  const fetched = async ({ url, from, size, bytes, hash }) => {
    const r = await fetch(url, { headers: { Range: `bytes=${from}-${from + bytes.length - 1}` } });
    // (not from a server that sends the whole file, nor of a file that has another size now)
    if (r.status !== 206 || +r.headers.get('Content-Range')?.split('/')[1] !== size) { await r.body?.cancel(); return NONE; }
    const part = new Uint8Array(await r.arrayBuffer()); counted(part.length);
    if (part.length !== bytes.length) return NONE;
    if (hash && [...new Uint8Array(await crypto.subtle.digest('SHA-256', part))].map((v) => v.toString(16).padStart(2, '0')).join('') !== hash) return NONE;
    bytes.set(part); return HERE;
  };
  const one = async (e) => {
    if (Atomics.compareExchange(e.state, 0, ASKED, COMING) !== ASKED) return;
    const state = await fetched(e).catch(() => NONE);
    Atomics.store(e.state, 0, state); Atomics.notify(e.state, 0);
  };
  let line = Promise.resolve();
  return (list) => { for (const e of list) line = line.then(() => one(e)); };
}
