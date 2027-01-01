// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Gabriel Perez <gabriel@garox.org>
// The desktop page: it boots (or restores) the guest, puts Linux programs' windows into the window manager, and draws the
// dock, the overview's search, the switcher and the panels.
// ?cold=1: boot from the disk image instead of the snapshot. ?open=isa:app,...: at start. ?ahead=0: start nothing ahead.
// ?worker=0: the kernel on this thread. ?profile=1: vm.profile() counts guest instructions.
import { createKernel, decodeSnapshotStream, encodeSnapshot, serveWasiPrograms, type KernelHandle } from "unkernel-web";
import { APPS, DOOM, DOOM_WASM, ISAS, OTHER, type App } from "./apps.ts";
import { attachWayland, type Conn, type Desk, type Mapped, type Show } from "./wl.ts";
import { WM, type Win } from "./wm.ts";

const params = new URLSearchParams(location.search);
const $ = <T extends HTMLElement>(id: string) => document.getElementById(id) as T;
const el = (tag: string, cls = "", html = "") => { const e = document.createElement(tag); e.className = cls; e.innerHTML = html; return e; };
const config = await (await fetch("config.json")).json() as { kernel: string; initrd: string; disk: string; snapshot?: string; snapshotBytes?: number; saved?: Saved; memoryMiB: number; cmdline: string; cpus?: number; doom?: boolean };
const apps = config.doom ? [...APPS, DOOM] : APPS;
const timings: Record<string, number> = {};
const isIsa = (i: string | null) => ISAS.some((x) => x.id === i);
let isa = isIsa(localStorage.getItem("isa")) ? localStorage.getItem("isa")! : "riscv64";
let vm: KernelHandle, desk: Desk | undefined, isUp!: () => void;
/** Linux runs and its windows can be shown. */
const up = new Promise<void>((r) => { isUp = r; });
const desks: Desk[] = [];
const conn = (w: Win) => desks.map((d) => d.conn(w)).find((c) => c);
const thumb = (w: Win, c: HTMLCanvasElement, mw: number, mh: number) => { for (const d of desks) d.thumb(w, c, mw, mh); };

const tileOf = (w: Win) => document.querySelector<HTMLElement>(`.app[data-app="${appOf(w)?.id ?? ""}"]`);
const wm = new WM($("space"), (w) => tileOf(w)?.getBoundingClientRect() ?? null);
const appOf = (w: Win) => apps.find((a) => a.ids.some((i) => i.toLowerCase().split(".").pop() === w.app));
const iconOf = (w: Win) => appOf(w)?.icon ?? OTHER;
const isaName = (i: string) => ISAS.find((x) => x.id === i)?.name ?? i;

// ---- starting programs
const ENV = "XDG_RUNTIME_DIR=/run/user/1000 WAYLAND_DISPLAY=wayland-0 XDG_SESSION_TYPE=wayland GDK_BACKEND=wayland GTK_THEME=Desk NO_AT_BRIDGE=1 GTK_A11Y=none DBUS_SESSION_BUS_ADDRESS=disabled: GIO_USE_VFS=local GIO_USE_VOLUME_MONITOR=unix GSETTINGS_BACKEND=memory XDG_CONFIG_HOME=/home/player/.config XDG_CACHE_HOME=/home/player/.cache XDG_DATA_DIRS=/usr/share LANG=C.UTF-8 HOME=/home/player LD_PRELOAD=/usr/lib/libmimalloc-insecure.so.2";
const quote = (s: string) => `'${s.replaceAll("'", "'\\''")}'`;
/** A command as the guest's user. (Said each time: the SDK's own default is an account "user", and root where there is none.) */
const exec = (cmd: string, args: string[], o: { timeout?: number } = {}) => vm.exec(cmd, args, { user: "player", ...o });
/** One start of a program, by the number its process has in MULTIISA_START. */
interface Start {
	id: number; app: App; isa: string; at: number; pid: number;
	/** Started ahead of its click: its window is held back, at the lowest priority, until somebody wants it. */
	spare: boolean;
	/** The spare's window, once it is there. */
	key: string | null;
	/** The frame that stands for the window until the program has drawn one. */
	splash: Win | null;
	shown: Promise<Win>; done(w: Win): void;
}
const starts = new Map<number, Start>();
const opened: { app: string; isa: string; ms: number; ahead: boolean }[] = [];
let ids = 0, restored = false;
function run(app: App, on: string, spare: boolean): Start {
	let done!: (w: Win) => void;
	const s: Start = { id: ++ids, app, isa: on, at: performance.now(), pid: 0, spare, key: null, splash: null, shown: new Promise<Win>((r) => { done = r; }), done: (w) => done(w) };
	starts.set(s.id, s);
	const log = `/tmp/${app.id}-${on}.log`;
	void exec("sh", ["-c", `cd /home/player; ${ENV} ${app.env ?? ""} MULTIISA_START=${s.id} setsid nice -n ${spare ? 19 : 0} on ${on} ${app.cmd.map(quote).join(" ")} </dev/null >${log} 2>&1 & echo $!`]).then((r) => {
		s.pid = Number(r.stdout.trim());
		if (ended.has(s.id)) return end(s); // (closed before it had a process)
		if (r.exitCode || !s.pid) return failed(s, r.stderr);
		if (s.spare !== spare) hurry(s);
	}, (e) => failed(s, String(e)));
	setTimeout(async () => { if (starts.has(s.id) && !s.key) failed(s, `no window: ${(await exec("tail", ["-n", "2", log])).stdout.trim()}`); }, 60000);
	return s;
}
/** The start is given up: its process and all it started end (setsid makes it a group, in a moment), and no window of it is shown. */
const ended = new Set<number>();
function end(s: Start) { starts.delete(s.id); ended.add(s.id); if (s.pid) void vm.exec("kill", ["-TERM", `-${s.pid}`, String(s.pid)], { user: "root" }); }
function failed(s: Start, why: string) {
	if (!starts.has(s.id)) return;
	end(s);
	if (s.splash) wm.remove(s.splash);
	tile(s.app, false);
	if (!s.spare) note(`${s.app.name} (${isaName(s.isa)}) did not open. ${why}`);
	else { noAhead.add(s.app); console.warn(`ahead: ${s.app.id} ${s.isa}: ${why}`); }
}
const tile = (a: App, busy: boolean) => document.querySelector(`.app[data-app=${a.id}]`)?.classList.toggle("start", busy);
/** A spare is wanted now: it and its shell get the ordinary priority. */
const hurry = (s: Start) => { if (s.pid) void vm.exec("sh", ["-c", `renice -n -19 -p $(ls /proc/${s.pid}/task) $(cat /proc/${s.pid}/task/*/children)`], { user: "root" }); };
async function start(app: App, on = isa): Promise<Win> {
	if (!isIsa(on)) throw new Error("no such instruction set");
	wm.setOverview(false);
	if (!desk) { tile(app, true); await up; tile(app, false); } // (a click while Linux starts counts)
	const ahead = [...starts.values()].find((s) => s.spare && s.app === app && s.isa === on), s = ahead ?? run(app, on, false);
	s.at = performance.now();
	s.spare = false;
	if (ahead) hurry(ahead);
	if (s.key) { const { key } = s; s.key = null; desk!.show(key, { tint: app.tint }); }
	else {
		tile(app, true);
		// A frame at once, with the program's size of last time; the program's own picture takes its place.
		const id = app.ids[0].split(".").pop()!;
		s.splash = splash(`start${s.id}`, app, on, app.name, wm.lastSize(id) ?? app.size, el("div", app.tint ? "splash dark" : "splash", app.icon), () => { s.splash = null; end(s); tile(app, false); });
	}
	const w = await s.shown;
	opened.push({ app: app.id, isa: on, ms: Math.round(performance.now() - s.at), ahead: !!ahead });
	(w as Win & { openMs?: number }).openMs = performance.now() - s.at;
	soon();
	return w;
}
/** A window that stands for a program's until that is there. */
function splash(id: string, app: App, on: string, title: string, body: { w: number; h: number }, content: HTMLElement, closed: () => void): Win {
	const w = wm.add({ id, app: app.ids[0].split(".").pop()!.toLowerCase(), title, body, content, hooks: { resized() {}, tiled() {}, focused() { for (const d of desks) d.wl.input.blur(); }, blurred() {}, visible() {}, moved() {}, close() { wm.remove(w); closed(); } } });
	w.isa = on;
	w.el.dataset.isa = on;
	w.bar.querySelector(".ico")!.innerHTML = app.icon;
	if (app.tint) { w.el.style.setProperty("--tint", app.tint); w.el.classList.add("dark"); }
	const b = w.bar.querySelector<HTMLElement>(".isa")!;
	b.hidden = false; b.dataset.isa = on; b.textContent = isaName(on);
	return w;
}
/** A window whose title is only its program's file name gets the program's name. */
const title = (id: string, t: string) => (!t || t.toLowerCase() === id ? apps.find((a) => a.ids.some((i) => i.toLowerCase().split(".").pop() === id))?.name ?? (t || id) : t);
/** A program's window is ready (wl.ts asks). */
function mapped(m: Mapped): Show {
	const s = m.conn?.start ? starts.get(Number(m.conn.start)) : undefined;
	if (m.conn?.start && ended.has(Number(m.conn.start))) return false;
	const { tint } = apps.find((a) => a.ids.some((i) => i.toLowerCase().split(".").pop() === m.app)) ?? {};
	if (closed.has(m.key)) { firstShown(); if (m.conn) void vm.exec("kill", [String(m.conn.pid)], { user: "root" }); return false; }
	if (!s) { const p = pictures.get(m.key); pictures.delete(m.key); return { tint, instead: p, size: p ? wm.bodySize(p) : null }; }
	if (s.spare) { s.key = m.key; soon(); return false; }
	const { splash } = s, was = splash && wm.wins.includes(splash) ? splash : null;
	// The splash had a default size, unless there is one from last time or the user has given it one.
	const now = was && wm.bodySize(was), kept = !!wm.lastSize(m.app) || (now && (now.w !== s.app.size.w || now.h !== s.app.size.h));
	return { instead: was, size: kept ? now : null, tint };
}
let firstShown!: () => void;
const shown = new Promise<void>((r) => { firstShown = r; });
function onmap(w: Win, c: Conn | null) {
	firstShown();
	w.bar.querySelector(".ico")!.innerHTML = iconOf(w);
	const b = w.bar.querySelector<HTMLElement>(".isa")!;
	b.onclick = () => void badge(w, b);
	const s = c?.start ? starts.get(Number(c.start)) : undefined;
	if (!s) return;
	starts.delete(s.id);
	tile(s.app, false);
	s.done(w);
}
/** A window went before anybody saw it. */
function gone(key: string) { for (const s of starts.values()) if (s.key === key) starts.delete(s.id); }

// ---- started ahead: one spare of every program for the chosen instruction set, one after the other, at the lowest priority
const AHEAD = params.get("ahead") === "0" ? 0 : 20;
const noAhead = new Set<App>(); // (one that did not open is not tried again)
let soonTimer = 0;
function soon() { clearTimeout(soonTimer); soonTimer = window.setTimeout(ahead, 600); }
function ahead() {
	if (!desk || !AHEAD) return;
	const all = [...starts.values()], spares = all.filter((s) => s.spare);
	if (all.some((s) => !s.key)) return soon(); // one at a time, and not beside a start somebody waits for
	const next = APPS.find((a) => !noAhead.has(a) && !spares.some((s) => s.app === a && s.isa === isa));
	if (!next) return;
	if (spares.length >= AHEAD) { const old = spares.find((s) => s.isa !== isa) ?? spares[0]; end(old); }
	run(next, isa, true);
	soon();
}
/** What this page knows of a machine it saves (drive.mjs puts it into config.json): the spares, the connections, the kernel. */
interface Saved { release: string; starts: { id: number; app: string; isa: string; pid: number }[]; conns: [number, Conn][]; windows: { key: string; app: string; isa: string; title: string; w: number; h: number; pic: string }[] }
const saved = async (): Promise<Saved> => ({ release, starts: [...starts.values()].filter((s) => s.key).map((s) => ({ id: s.id, app: s.app.id, isa: s.isa, pid: s.pid })), conns: await desk!.conns(), windows: wm.wins.filter((w) => appOf(w)).map((w) => {
	const { w: bw, h } = wm.bodySize(w), c = document.createElement("canvas");
	thumb(w, c, bw, h);
	return { key: w.id, app: appOf(w)!.id, isa: w.isa, title: w.title, w: bw, h, pic: c.toDataURL("image/webp", 0.9) };
}) });
/** A resumed machine's windows as they looked when it was saved: here at once, the machine a second or two later. */
const pictures = new Map<string, Win>();
/** Those closed before the machine was there: their programs are ended when it is. */
const closed = new Set<string>();
function picture({ windows }: Saved) {
	for (const { key, app: a, isa: on, title, w, h, pic } of windows) {
		const app = apps.find((x) => x.id === a)!, img = Object.assign(new Image(), { src: pic, className: "picture", draggable: false });
		pictures.set(key, splash(`was-${key}`, app, on, title, { w, h }, img, () => { pictures.delete(key); closed.add(key); }));
	}
}
let release = "";
function resumed(list: Saved["starts"]) {
	for (const { id, app, isa, pid } of list) {
		let done!: (w: Win) => void;
		starts.set(id, { id, app: apps.find((a) => a.id === app)!, isa, pid, at: 0, spare: true, key: null, splash: null, shown: new Promise<Win>((r) => { done = r; }), done: (w) => done(w) });
		ids = Math.max(ids, id + 1000);
	}
}
let noteTimer = 0;
function note(text: string) { const n = $("note"); n.textContent = text; n.hidden = false; clearTimeout(noteTimer); noteTimer = window.setTimeout(() => { n.hidden = true; }, 6000); }

// ---- the dock
function setIsa(i: string) {
	isa = i;
	localStorage.setItem("isa", i);
	for (const b of $("isa").children as Iterable<HTMLElement>) b.setAttribute("aria-checked", String(b.dataset.isa === i));
	soon();
}
for (const i of ISAS) {
	const b = el("button", "", i.name);
	b.dataset.isa = i.id; b.setAttribute("role", "radio"); b.title = `Open programs as ${i.name}`;
	b.onclick = () => setIsa(i.id);
	$("isa").append(b);
}
setIsa(isa);
for (const a of apps) {
	const b = el("button", "app", `${a.icon}<span class="dots"></span>`);
	b.dataset.app = a.id; b.setAttribute("aria-label", a.name);
	b.onclick = (e) => {
		closePop();
		const own = windowsOf(a);
		// A click shows the program's window, or the next one of them; with none, or with Shift, it starts it.
		if (!own.length || e.shiftKey) return void start(a);
		if (own.length === 1 && wm.focus === own[0] && !own[0].min) return wm.minimize(own[0]);
		wm.activate(wm.focus && own.includes(wm.focus) ? own[0] : own.at(-1)!);
	};
	b.oncontextmenu = (e) => { e.preventDefault(); menu(b, [...ISAS.map((i) => ({ text: `New window, ${i.name}`, run: () => void start(a, i.id) })), ...(a === DOOM ? ISAS.map((i) => ({ text: `The ${i.name} build as wasm, by pisco`, run: () => void start(DOOM_WASM, i.id) })) : []), ...(windowsOf(a).length ? [{ text: "Close all", run: () => windowsOf(a).forEach((w) => w.hooks.close()) }] : [])]); };
	b.onpointerenter = (e) => { if (e.pointerType === "mouse") hoverSoon(a, b); };
	b.onpointerleave = () => leaveSoon();
	$("apps").append(b);
}
const windowsOf = (a: App) => wm.wins.filter((w) => !w.parent && appOf(w) === a);
wm.onchange = () => {
	for (const b of document.querySelectorAll<HTMLElement>(".app")) {
		const own = windowsOf(apps.find((a) => a.id === b.dataset.app)!);
		b.querySelector(".dots")!.replaceChildren(...own.slice(0, 5).map((w) => { const i = el("i", w.min ? "off" : ""); i.dataset.isa = w.isa; return i; }));
	}
};

// ---- panels: the dock's previews, menus, a window's facts
const pop = $("pop");
let popTimer = 0, live = 0;
function openPop(at: DOMRect, fill: (p: HTMLElement) => void) {
	clearTimeout(popTimer); clearInterval(live);
	pop.innerHTML = ""; pop.hidden = false;
	fill(pop);
	const r = pop.getBoundingClientRect(), up = at.y > innerHeight / 2;
	pop.style.left = `${Math.max(8, Math.min(innerWidth - r.width - 8, at.x + at.width / 2 - r.width / 2))}px`;
	pop.style.top = `${up ? at.y - r.height - 10 : at.bottom + 6}px`;
}
function closePop() { clearTimeout(popTimer); clearInterval(live); pop.hidden = true; pop.innerHTML = ""; }
function hoverSoon(a: App, b: HTMLElement) {
	clearTimeout(popTimer);
	popTimer = window.setTimeout(() => {
		const own = windowsOf(a);
		openPop(b.getBoundingClientRect(), (p) => {
			if (!own.length) { p.innerHTML = `<div class="facts"><b>${a.name}</b></div>`; return; }
			const t = el("div", "thumbs");
			const draw = own.map((w) => { const c = card(w, 190, 130); c.onclick = () => { closePop(); wm.activate(w); }; t.append(c); return () => thumb(w, c.querySelector("canvas")!, 190, 130); });
			draw.forEach((d) => d());
			live = window.setInterval(() => draw.forEach((d) => d()), 250);
			p.append(t);
		});
	}, pop.hidden ? 320 : 60);
}
const leaveSoon = () => { clearTimeout(popTimer); popTimer = window.setTimeout(closePop, 220); };
pop.onpointerenter = () => clearTimeout(popTimer);
pop.onpointerleave = () => { if (pop.querySelector(".thumbs")) leaveSoon(); };
function card(w: Win, mw: number, mh: number) {
	const c = el("button", "thumb", `<canvas></canvas><div>${iconOf(w)}<span class="t"></span><span class="isa"></span></div>`), i = c.querySelector<HTMLElement>(".isa")!;
	i.dataset.isa = w.isa; i.textContent = isaName(w.isa);
	c.querySelector(".t")!.textContent = w.title || appOf(w)?.name || w.app;
	thumb(w, c.querySelector("canvas")!, mw, mh);
	return c;
}
function menu(at: HTMLElement, items: { text: string; key?: string; run(): void }[]) {
	openPop(at.getBoundingClientRect(), (p) => {
		const m = el("div", "menu");
		for (const i of items) { const b = el("button", "", `<span>${i.text}</span>${i.key ? `<kbd>${i.key}</kbd>` : ""}`); b.onclick = () => { closePop(); i.run(); }; m.append(b); }
		p.append(m);
	});
}
const facts = (rows: [string, string][]) => { const d = el("dl", "facts"); for (const [k, v] of rows) { const a = el("dt"), b = el("dd"); a.textContent = k; b.textContent = v; d.append(a, b); } return d; };
/** The badge in a title bar: the process behind the window. */
async function badge(w: Win, at: HTMLElement) {
	if (!conn(w)) return;
	const c = conn(w)!, r = await exec("sh", ["-c", `sed -n 's/^VmRSS:[^0-9]*\\([0-9]*\\).*/\\1/p;s/^Threads:[^0-9]*//p' /proc/${c.pid}/status; cut -d' ' -f14,15 /proc/${c.pid}/stat`]);
	const [rss, threads, cpu] = r.stdout.trim().split("\n"), ms = (w as Win & { openMs?: number }).openMs;
	openPop(at.getBoundingClientRect(), (p) => p.append(facts([["Instruction set", isaName(w.isa)], ["Runs as", c.window.includes("aot") ? "wasm, translated ahead of time" : "kwemu, compiled while it runs"], ["Program", c.exe.replace(/^\/isa\/[^/]+/, "")], ["Process", String(c.pid)], ["Threads", threads ?? "?"], ["Memory", `${(Number(rss) / 1024).toFixed(1)} MiB`], ["CPU time", `${(cpu ?? "0 0").split(" ").reduce((s, v) => s + Number(v), 0) / 100} s`], ...(ms ? [["Opened in", `${(ms / 1000).toFixed(2)} s`] as [string, string]] : [])])));
}
$("dock").addEventListener("mousedown", (e) => e.preventDefault()); // the keyboard stays with the program
$("machine").onclick = async () => {
	if (!desk) return;
	const r = await vm.exec("sh", ["-c", "uname -r; awk '/MemTotal|MemAvailable/{print $2}' /proc/meminfo; cut -d' ' -f1 /proc/uptime; for p in /proc/[0-9]*/exe; do dd if=$p bs=1 skip=18 count=1 2>/dev/null | od -An -tu1; done | sort | uniq -c"], { user: "root" });
	const [rel, total, avail, up, ...ms] = r.stdout.trim().split("\n"), n: Record<string, string> = {};
	for (const m of ms) { const [k, id] = m.trim().split(/\s+/); n[id] = k; }
	openPop($("machine").getBoundingClientRect(), (p) => {
		p.append(facts([["Linux", rel], ["Memory", `${((Number(total) - Number(avail)) / 1024).toFixed(0)} of ${(Number(total) / 1024).toFixed(0)} MiB`], ["Up", `${Number(up).toFixed(0)} s`], ["x86-64 processes", n["62"] ?? "0"], ["AArch64 processes", n["183"] ?? "0"], ["RISC-V processes", n["243"] ?? "0"], ["Started ahead", [...starts.values()].filter((s) => s.key).map((s) => s.app.name).join(", ") || "nothing"]]), el("hr"));
		const m = el("div", "menu");
		for (const [text, key, run] of [["All windows", "Ctrl Alt Space", () => wm.setOverview(true)], ["One column per instruction set", "Ctrl Alt G", () => wm.byIsa(ISAS.map((i) => i.id))], ["Next window", "Alt Tab or Alt `", () => { step(1); commit(); }], ["Window to a side or corner", "Ctrl Alt arrows", () => {}], ["Full screen", "", () => void document.documentElement.requestFullscreen().then(() => (navigator as never as { keyboard?: { lock(k: string[]): Promise<void> } }).keyboard?.lock(["Tab", "AltLeft", "Escape"]))]] as [string, string, () => void][]) {
			const b = el("button", "", `<span>${text}</span><kbd>${key}</kbd>`); b.onclick = () => { closePop(); run(); }; m.append(b);
		}
		p.append(m);
	});
};
addEventListener("pointerdown", (e) => { if (!pop.hidden && !(e.target as Element).closest("#pop, #machine, .isa, .app")) closePop(); }, true);

// ---- overview
$("show").onclick = () => wm.setOverview(!wm.overview);
const find = $<HTMLInputElement>("find");
let pick = 0;
const matches = () => { const q = find.value.trim().toLowerCase(); return q ? apps.filter((a) => `${a.name} ${a.words}`.toLowerCase().includes(q)).flatMap((a) => [isa, ...ISAS.map((i) => i.id).filter((i) => i !== isa)].map((i) => ({ a, i }))).slice(0, 6) : []; };
function drawFound() {
	const m = matches();
	pick = Math.min(pick, Math.max(0, m.length - 1));
	$("found").replaceChildren(...m.map(({ a, i }, k) => { const b = el("button", k === pick ? "on" : "", `${a.icon}<span>${a.name}</span><span class="isa" data-isa="${i}">${isaName(i)}</span>`); b.onclick = () => void start(a, i); return b; }));
}
find.oninput = () => { pick = 0; drawFound(); };
find.onkeydown = (e) => {
	const m = matches();
	if (e.key === "ArrowDown" || e.key === "ArrowUp") { e.preventDefault(); pick = (pick + (e.key === "ArrowDown" ? 1 : -1) + m.length) % Math.max(1, m.length); drawFound(); }
	else if (e.key === "Enter" && m[pick]) void start(m[pick].a, m[pick].i);
};
new MutationObserver(() => {
	if (wm.overview) { closePop(); for (const d of desks) d.wl.input.blur(); find.value = ""; drawFound(); find.focus(); } else { find.blur(); if (wm.focus) wm.focus.hooks.focused(); }
}).observe(document.body, { attributeFilter: ["class"], attributes: true });
$("space").addEventListener("pointerdown", (e) => { if (e.target === $("space") && wm.overview) wm.setOverview(false); });

// ---- the switcher and the keyboard
let order: Win[] = [], at = 0;
const sw = $("switcher");
function step(d: number) {
	if (sw.hidden) {
		order = wm.wins.filter((w) => !w.parent).reverse();
		if (order.length < 2 && !order[0]?.min) return;
		at = 0;
		sw.replaceChildren(...order.map((w) => card(w, 170, 116)));
		sw.hidden = false;
	}
	at = (at + d + order.length) % order.length;
	[...sw.children].forEach((c, i) => c.classList.toggle("on", i === at));
}
function commit() { if (sw.hidden) return; sw.hidden = true; const w = order[at]; if (w && wm.wins.includes(w)) wm.activate(w); }
addEventListener("keydown", (e) => {
	const take = () => { e.preventDefault(); e.stopImmediatePropagation(); };
	if (e.altKey && !e.ctrlKey && (e.code === "Tab" || e.code === "Backquote")) { take(); step(e.shiftKey ? -1 : 1); return; }
	if (!sw.hidden && e.key === "Escape") { take(); sw.hidden = true; return; }
	if (wm.overview && e.key === "Escape") { take(); wm.setOverview(false); return; }
	if (!e.ctrlKey || !e.altKey) return;
	const w = wm.focus, dir = ({ ArrowLeft: "left", ArrowRight: "right", ArrowUp: "up", ArrowDown: "down" } as const)[e.code as "ArrowLeft"];
	if (e.code === "Space") { take(); wm.setOverview(!wm.overview); }
	else if (e.code === "KeyG") { take(); wm.byIsa(ISAS.map((i) => i.id)); }
	else if (e.code === "KeyT") { take(); void start(APPS[0]); }
	else if (dir && w) { take(); wm.push(w, dir); }
}, true);
addEventListener("keyup", (e) => { if (e.key === "Alt" && !sw.hidden) { e.stopImmediatePropagation(); commit(); } }, true);

// ---- the machine
/** One of the guest's two relays (guest/kw-init): 1023 for ordinary programs, 1024 for one that draws all the time. */
async function attach(output: string, port: number, name: string, conns?: [number, Conn][]) {
	const d = await attachWayland(vm, wm, { output: $(output), port, name, conns, log: (m) => console.warn(m), title, mapped, gone, onmap });
	desks.push(d);
	return d;
}
async function boot() {
	const t0 = performance.now(), worker = params.get("worker") !== "0";
	const kernel = WebAssembly.compileStreaming(fetch(config.kernel));
	const common = { memoryMiB: config.memoryMiB, vsock: true, shm: true, ...(params.has("profile") ? { profile: true } : {}), log: (m: string) => console.log(m), ...(config.cpus ? { cpus: config.cpus } : {}), ...(worker ? { worker: true as const } : {}), distro: new URL(config.disk, location.href).href };
	if (config.snapshot && !params.get("cold")) {
		$("boot").textContent = "Resuming Linux";
		if (config.saved) picture(config.saved);
		document.body.classList.remove("booting");
		const [r, disk] = await Promise.all([fetch(config.snapshot), fetch(config.disk, { method: "HEAD" })]);
		// (config.snapshotBytes: the size unpacked, of a snapshot stored gzipped)
		const body = config.snapshotBytes ? r.body!.pipeThrough(new DecompressionStream("gzip") as never) as ReadableStream<Uint8Array> : r.body!;
		const s = await decodeSnapshotStream(body, config.snapshotBytes ?? Number(r.headers.get("content-length")), { byob: !config.snapshotBytes });
		// The snapshot names its disk by URL and ETag, which are another server's now. That it is the same image is checked
		// by its content still: size, UUID (mkimage.sh makes it from the files), label and first blocks.
		for (const d of s.snapshot.disks ?? []) (d as { stamp?: string }).stamp = `base ${common.distro} ${disk.headers.get("content-length")} ${disk.headers.get("etag") ?? disk.headers.get("last-modified") ?? ""}`;
		vm = await createKernel({ ...common, kernel: await kernel, restore: s.snapshot } as never);
		restored = true;
		if (config.saved) resumed(config.saved.starts);
	} else {
		const initrd = new Uint8Array(await (await fetch(config.initrd)).arrayBuffer());
		vm = await createKernel({ ...common, kernel: await kernel, initrd, cmdline: config.cmdline } as never);
	}
	vm.onOutput((b) => console.log(`[guest] ${new TextDecoder().decode(b)}`));
	// The guest's own wasm programs (Doom as pisco translated it) run beside it, each in a worker of the page.
	serveWasiPrograms(vm.vsock!, { log: (m: string) => console.log(m) });
	timings.created = performance.now() - t0;
	const d = attach("output", 1023, "", restored ? config.saved?.conns : undefined);
	void attach("direct", 1024, "direct");
	// Ready: a new machine when it runs a command, a resumed one when its windows are here.
	const running = restored && config.saved?.windows.length ? shown : exec("uname", ["-r"], { timeout: 60000 }).then((r) => { release = r.stdout.trim(); });
	if (restored && config.saved) release = config.saved.release;
	desk = await d;
	await running;
	isUp();
	setTimeout(() => { for (const p of pictures.values()) wm.remove(p); pictures.clear(); }, 5000); // (none is left, unless its program was gone)
	timings.ready = performance.now() - t0;
	$("boot").textContent = `Linux ${release.split(/[-+]/)[0]}, ${restored ? "resumed" : "booted"} in ${(timings.ready / 1000).toFixed(2)} s`;
	document.body.classList.remove("booting");
	void vm.exited.then((r) => note(`Linux stopped (${JSON.stringify(r)}). Reload the page to start it again.`));
}
// (for the console and drive.mjs)
Object.assign(window, { __desk: { wm, encodeSnapshot, setIsa, saved, starts, timings, opened, start: (a: string, i: string, wasm = false) => start(wasm ? DOOM_WASM : apps.find((x) => x.id === a)!, i), get vm() { return vm; }, get desk() { return desk; }, desks } });
try {
	await boot();
	const open = params.get("open") ?? (restored ? "" : "riscv64:terminal,x86_64:editor");
	await Promise.all(open.split(",").filter(Boolean).map((p) => { const [i, a] = p.split(":"), app = apps.find((x) => x.id === a); return app && isIsa(i) && start(app, i); }));
	timings.opened = performance.now();
	soon();
} catch (e) {
	document.body.classList.remove("booting");
	$("boot").textContent = "Linux did not start";
	note(String((e as Error).message ?? e));
	console.error(e);
	timings.failed = 1;
}
