// SPDX-License-Identifier: GPL-2.0-or-later
// Teleport (web/browser/state.js): the machine goes from this page to another device, from the same moment. A click
// takes a snapshot, stops the machine, puts the file where the other device can fetch it and shows a link and its QR
// code. The page that opens the link goes on from that snapshot and holds the machine; this one says where it went,
// with "take back" (the holder snapshots, hands over, and this page goes on from there) and "fork here" (this page
// goes on from its own last snapshot, a branch of its own). Who holds the machine is the room's lease:
//   without &turso: the server's files (tools/serve.mjs --states): /state/room-<id>.db, the state, pushed whole by
//     the holder after each snapshot; /state/room-<id>.json, the lease
//   with &turso: the replica itself; the lease in its key-value store (machine:lease:<id>), pulled and pushed
// The lease: { holder, holderHost, snapshot, click (the sender's clock at the click), bytes, arrived (ms from the
// click to the holder's first output), want: { device, host } (someone asks for it back) }
import { el, MB, ms } from './ui.js';

const css = `.pisco-ui.tp{position:fixed;inset:0;background:#0b0b10e0;display:flex;align-items:center;justify-content:center;z-index:20;font:14px/1.5 system-ui,sans-serif;color:#dde}
.pisco-ui.tp .box{background:#1c1c24;border:1px solid #556;border-radius:10px;padding:1.2em 1.5em;max-width:34em;text-align:center}
.pisco-ui.tp h2{margin:0 0 .3em;font-size:20px;color:#fff}.pisco-ui.tp svg{width:17em;height:17em;margin:.6em auto;display:block}
.pisco-ui.tp input{width:100%;box-sizing:border-box;font:11px monospace;background:#111;color:#ddd;border:1px solid #445;padding:.3em}
.pisco-ui.tp .num{font:600 22px system-ui;color:#8f8;margin:.3em 0}.pisco-ui.tp .dim{color:#889;font-size:12px}
.pisco-ui.toast{position:fixed;left:.6em;bottom:4.2em;background:#1c2a20f0;border:1px solid #4a7;border-radius:8px;padding:.5em .8em;font:13px/1.4 system-ui,sans-serif;color:#dfd;z-index:15}
.pisco-ui.toast b{font-size:18px;color:#8f8}`;
const POLL = 1000;

export function startTeleport(s) {
  const { q, host, turso, say } = s;
  // who holds the lease: this tab (two tabs of one browser are one device in the file's heads, two holders here)
  const tabId = sessionStorage.getItem('pisco-tab') || [...crypto.getRandomValues(new Uint8Array(2))].map((x) => x.toString(16).padStart(2, '0')).join('');
  sessionStorage.setItem('pisco-tab', tabId);
  const device = `${s.device}.${tabId}`;
  document.head.append(el('style', { textContent: css }));
  let room = q.get('room'), overlay = null, away = false, state = 'none', polling = null, holder = false, handing = false;
  const roomDb = () => `room-${room}.db`, roomJson = () => `/state/room-${room}.json`, key = () => `machine:lease:${room}`;
  // the lease, wherever it is
  const read = async () => {
    if (turso) { await s.db().pull().catch(() => {}); const v = await s.afs().kv.get(key()); return v ? (typeof v === 'string' ? JSON.parse(v) : v) : null; }
    const r = await fetch(roomJson(), { cache: 'no-store' }); return r.ok ? r.json() : null;
  };
  const write = async (lease) => {
    if (turso) { await s.afs().kv.set(key(), lease); await s.cloudPush(); return; }
    const r = await fetch(roomJson(), { method: 'PUT', body: JSON.stringify(lease) }); if (!r.ok) throw new Error(`lease: ${r.status}`);
  };
  const update = async (f) => { const l = (await read()) || {}; const n = { ...l, ...f(l) }; await write(n); return n; };
  // the state where the other device fetches it: the server's room file (the replica is already where it is)
  const put = async () => (turso ? { bytes: 0 } : s.push(roomDb()));
  const linkFor = (snapshot) => {
    const u = new URL(location.href);
    for (const k of ['fresh', 'at', 'pull', 'push', 'snapshot_on', 'state_url', 'turso_token', 'autosave']) u.searchParams.delete(k);
    if (q.get('image')) u.searchParams.set('image', new URL(q.get('image'), location.href).href);
    // (the machine in a file of its own there, pisco-<name>-<room>.db: a tab of this browser can open it beside this one)
    u.searchParams.set('room', room); u.searchParams.set('state', `${q.get('state') || s.file.replace(/^pisco-|(\.[0-9a-f]{6})?\.db$/g, '')}-${room}`);
    u.searchParams.set('tp', '1');   // (a teleport: its numbers on screen there)
    if (turso) u.searchParams.set('at', snapshot); else u.searchParams.set('state_url', new URL(`/state/${roomDb()}`, location.href).href);
    return u.href;
  };
  const qr = async (text) => { try { const { qrcode } = await import('/npm/qrcode-browser.js'); const c = qrcode(0, 'L'); c.addData(text); c.make(); const d = el('div'); d.innerHTML = c.createSvgTag({ cellSize: 4, margin: 4, scalable: true }); return d; }
    catch (e) { return el('div', { className: 'dim', textContent: `no QR code (${e.message}: tools/setup-agentfs.sh installs its encoder)` }); } };
  const show = (...kids) => { overlay?.remove(); overlay = el('div', { className: 'pisco-ui tp' }, el('div', { className: 'box' }, ...kids)); document.body.append(overlay); };
  const hide = () => { overlay?.remove(); overlay = null; };
  const btn = (label, fn, cls = '') => el('button', { textContent: label, className: cls, onclick: (e) => { e.currentTarget.blur(); return fn().catch((err) => say(err.message, 'bad')); } });
  const freeze = () => { if (!away) { away = true; s.stop(); } };
  const leave = (params = {}) => { const u = new URL(location.href); u.searchParams.delete('room'); u.searchParams.delete('fork'); for (const [k, v] of Object.entries(params)) u.searchParams.set(k, v); location.href = u.href; };
  const poll = (fn) => { clearInterval(polling); polling = setInterval(() => fn().catch((e) => say(`teleport: ${e.message}`, 'warn')), POLL); };

  // this page is not the holder any more: it says where the machine is, and offers it back or a fork
  const moved = (l) => {
    freeze(); state = 'moved';
    show(el('h2', { textContent: `Moved to ${l.holderHost || l.holder}` }),
      l.arrived ? el('div', { className: 'num', textContent: `${MB(l.bytes || 0)} · ${(l.arrived / 1000).toFixed(1)} s` }) : null,
      el('div', { className: 'dim', textContent: l.arrived ? 'pushed, and from the click to its first output there' : 'it is going on there' }),
      el('div', {}, btn('Take back', takeBack, 'main'), btn('Fork here', async () => { if (turso) { await s.fork(s.afs(), s.device); await s.cloudPush(); } leave({ at: s.current(), fork: '1' }); }), btn('Hide', async () => hide())));
    poll(async () => { const n = await read(); if (n?.arrived && !l.arrived) moved(n); });
  };
  // the holder is asked for the machine: a snapshot, the state where the asker fetches it, the lease handed over
  const handOver = async (want) => {
    if (handing) return; handing = true;
    const snap = await s.snapshot('teleport'); freeze(); const p = await put();
    await update(() => ({ holder: want.device, holderHost: want.host, snapshot: snap.id, click: Date.now(), bytes: p.bytes, arrived: null, want: null }));
    moved({ holder: want.device, holderHost: want.host });
  };
  // the holder keeps its state where the room's other devices fetch it (after each snapshot), and listens
  const hold = () => {
    holder = true; state = 'holding'; s.draw().catch(() => {});
    poll(async () => { const l = await read(); if (!l) return; if (l.want && l.want.device !== device) await handOver(l.want); else if (l.holder && l.holder !== device) moved(l); });
  };
  async function takeBack() {
    const t = performance.now(); state = 'asking';
    await update(() => ({ want: { device, host, at: Date.now() } }));
    show(el('h2', { textContent: 'Taking it back…' }), el('div', { className: 'dim', textContent: 'the other device snapshots and hands it over' }));
    poll(async () => {
      const l = await read();
      // (at: the snapshot handed over; none: where the machine is, its newest snapshot)
      const go = (at) => leave({ room, tp: '1', ...(at ? { at } : {}), ...(turso ? {} : { state_url: new URL(`/state/${roomDb()}`, location.href).href }) });
      if (l?.holder === device) go(l.snapshot);
      else if (performance.now() - t > 15000) { await update(() => ({ holder: device, holderHost: host, want: null, click: Date.now(), arrived: null })); go(null); }   // (no answer: taken from the last state it kept)
    });
  }

  return {
    away: () => away,
    // a snapshot refused (web/state.mjs: MOVED): the lease is another device's, the machine runs there
    movedAway(lease) { if (state !== 'moved') moved({ holder: lease?.device, holderHost: lease?.device }); },
    // the Teleport button: snapshot, stop, push, a link and its QR code; then wait for the other device
    async send() {
      const t = performance.now(), click = Date.now();
      if (!room) { room = [...crypto.getRandomValues(new Uint8Array(4))].map((x) => x.toString(16).padStart(2, '0')).join(''); const u = new URL(location.href); u.searchParams.set('room', room); history.replaceState(null, '', u.href); }
      show(el('h2', { textContent: 'Teleport…' }), el('div', { className: 'dim', textContent: 'a snapshot, then the file where the other device fetches it' }));
      let snap; try { snap = await s.snapshot('teleport'); } catch (e) { hide(); throw e; }   // (nothing changed: the machine goes on here)
      freeze();
      const p = await put(), bytes = turso ? snap.pushed?.bytes || 0 : p.bytes;
      await write({ holder: null, offeredBy: device, offeredHost: host, snapshot: snap.id, click, bytes, arrived: null, want: null });
      const link = linkFor(snap.id);
      const stages = `snapshot ${(snap.captured / 1000).toFixed(1)} s · saved ${(snap.saved / 1000).toFixed(1)} s · ${turso ? 'pushed to Turso' : 'pushed'} ${MB(bytes)} · ${ms(t)} in all`;
      say(`teleport: ${stages}`); state = 'offered';
      show(el('h2', { textContent: 'Scan to continue there' }), await qr(link),
        el('div', { className: 'num', textContent: `${MB(bytes)} · ${ms(t)}` }), el('div', { className: 'dim', textContent: stages }),
        el('input', { value: link, readOnly: true, onclick: (e) => e.target.select() }),
        el('div', {}, btn('Copy link', async () => { await navigator.clipboard.writeText(link); say('the link is copied'); }), btn('Open here in a new tab', async () => { window.open(link, '_blank'); }),
          btn('Cancel: go on here', async () => { await update(() => ({ holder: device, holderHost: host })); leave({ at: snap.id }); })));
      poll(async () => { const l = await read(); if (l?.holder && l.holder !== device) moved(l); });
    },
    // this page went on from a snapshot: in a room, it takes the lease (the machine is here now)
    async arrived(manifest) {
      if (!room) return;
      const l = await read().catch(() => null);
      await update(() => ({ holder: device, holderHost: host, snapshot: manifest.id, want: null, arrived: null, click: l?.click || Date.now() })).catch((e) => say(`teleport: ${e.message}`, 'warn'));
      hold();
    },
    // its first output: the numbers on screen, and in the lease for the page it came from
    async firstOutput(times) {
      if (!times.fetched) return;   // (only what came from elsewhere: a teleport, or a link to a fixed snapshot)
      const l = room ? await read().catch(() => null) : null, since = l?.click ? Date.now() - l.click : null, bytes = times.fetched?.bytes ?? l?.bytes ?? 0;
      const stages = [times.fetched && `fetched ${(times.fetched.ms / 1000).toFixed(1)} s`, `opened ${(times.opened / 1000).toFixed(1)} s`, times.read !== undefined && `read ${(times.read / 1000).toFixed(1)} s`, `the state opened at ${(times.start / 1000).toFixed(1)} s, AgentFS ${(times.lib / 1000).toFixed(1)} s`, times.restored && `memory handed over at ${(times.restored / 1000).toFixed(1)} s`, `first output at ${(times.output / 1000).toFixed(1)} s after the page opened`].filter(Boolean).join(' · ');
      say(`teleported: ${MB(bytes)}${since !== null ? `, ${(since / 1000).toFixed(1)} s from the click` : ''}: ${stages}`);
      const toast = el('div', { className: 'pisco-ui toast' }, el('b', { textContent: `${MB(bytes)} · ${((since ?? times.output) / 1000).toFixed(1)} s` }), el('br'),
        el('span', { textContent: `${since !== null ? 'from the click there to the first output here' : 'from loading to the first output'} · ${stages}` }));
      document.body.append(toast); setTimeout(() => toast.remove(), 12000);
      if (room && since !== null) await update(() => ({ arrived: since, bytes })).catch(() => {});
    },
    // after each snapshot of the holder: the room's state follows
    async saved() { if (room && holder && !away && !turso) await put().catch((e) => say(`teleport: ${e.message}`, 'warn')); },
    card: () => (room ? el('div', { className: 'dim', textContent: `room ${room} · ${state}` }) : null),
  };
}
