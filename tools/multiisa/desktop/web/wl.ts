// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Gabriel Perez <gabriel@garox.org>
// Linux programs' windows in the window manager (wm.ts): wland (https://github.com/pithings/wland), a Wayland compositor
// in wasm, runs in this page; its relay in the guest hands it every program's protocol over vsock, and the pixels are
// read from the guest's memory (vm.shm). Each xdg_toplevel's element goes into a window of its own.
//
// Sizes go both ways. A size the user gives is asked of the program (requestResize) and the frame does not wait: until the
// program has drawn it the content keeps its size, cut at the frame or on the program's own background colour. One request
// is in flight at a time, the newest size next, so a slow program is never behind by more than one frame of its own. A
// size the program takes by itself (a dialog that grows, a terminal's whole cells) the frame takes, but not while a
// request is unanswered: that size answers an older one.
import { createStreamLink, createWland, EDGE_BOTTOM, EDGE_LEFT, EDGE_RIGHT, EDGE_TOP, ROLE_POPUP, type Event as WlEvent, type ViewWindow, type Wland } from "wland/client";
import type { KernelHandle } from "unkernel-web";
import { BAR, WM, type Tile, type Win } from "./wm.ts";

type Shm = NonNullable<KernelHandle["shm"]>;
type ShmFile = Awaited<ReturnType<Shm["openId"]>>;

export interface Conn { pid: number; isa: string; comm: string; exe: string; window: string; /** The page's number for the start it comes of (main.ts), or "". */ start: string }
/** A program's window whose connection is known, before it is shown. */
export interface Mapped { key: string; conn: Conn | null; app: string; parent: boolean }
/** Not to be shown yet; or shown, in place of another window (a splash). */
export type Show = false | { instead?: Win | null; size?: { w: number; h: number } | null; /** The title bar's colour, for a program without a quiet top edge. */ tint?: string };
interface Host {
	v: ViewWindow;
	win: Win | null;
	/** "asked": who it is, is being asked; "held": main.ts keeps it back. */
	wait: "" | "asked" | "held";
	/** The size asked for and not yet drawn: the request's token, its configure's serial (-1: not seen yet). */
	asked: { token: number; serial: number; w: number; h: number } | null;
	/** The size to ask for next. */
	next: { w: number; h: number } | null;
	/** What the last user resize held still: the right side, the bottom. */
	hold: { right: boolean; bottom: boolean };
	live: boolean;
	/** Minimized or not, as this page asked for it and the compositor has not said yet. */
	hiding: boolean[];
	tint: string;
	tintAt: number;
	pos: string;
}

const EDGES: Record<number, string> = { [EDGE_TOP]: "n", [EDGE_BOTTOM]: "s", [EDGE_LEFT]: "w", [EDGE_RIGHT]: "e", [EDGE_TOP | EDGE_LEFT]: "nw", [EDGE_TOP | EDGE_RIGHT]: "ne", [EDGE_BOTTOM | EDGE_LEFT]: "sw", [EDGE_BOTTOM | EDGE_RIGHT]: "se" };
const SIDES: Record<Tile, number> = { l: EDGE_LEFT | EDGE_TOP | EDGE_BOTTOM, r: EDGE_RIGHT | EDGE_TOP | EDGE_BOTTOM, tl: EDGE_TOP | EDGE_LEFT, tr: EDGE_TOP | EDGE_RIGHT, bl: EDGE_BOTTOM | EDGE_LEFT, br: EDGE_BOTTOM | EDGE_RIGHT, max: 0 };
const NAMES: Record<string, string> = Object.assign(Object.create(null), { x86_64: "x86-64", aarch64: "AArch64", riscv64: "RISC-V", i386: "i386" });
const px = (s: string) => parseFloat(s) || 0;

export interface Desk {
	wl: Wland;
	hosts: Map<string, Host>;
	/** A window's program, once known. */
	conn(w: Win): Conn | undefined;
	/** What is known of every connection now. */
	conns(): Promise<[number, Conn][]>;
	/** Show a window that was held back. */
	show(key: string, how: Exclude<Show, false>): Win | null;
	/** A small live picture of a window. */
	thumb(w: Win, canvas: HTMLCanvasElement, maxW: number, maxH: number): void;
	stats: { commits: number; opens: number; reads: number; readMs: number; asks: number; answers: number; answerMs: number };
}

export async function attachWayland(vm: KernelHandle, wm: WM, o: { output: HTMLElement; /** The relay's vsock port, and what this one's window ids begin with. */ port: number; name: string; /** Connections already asked for (conninfo): a resumed machine's. */ conns?: [number, Conn][]; log(s: string): void; title(app: string, title: string): string; mapped(m: Mapped): Show; gone(key: string): void; onmap(w: Win, c: Conn | null): void }): Promise<Desk> {
	const shm = vm.shm!, hosts = new Map<string, Host>(), conns = new Map<number, Promise<Conn>>((o.conns ?? []).map(([n, c]) => [n, Promise.resolve(c)])), known = new Map<Win, Conn>(), held = new Map<string, Conn>();
	const stats = { commits: 0, opens: 0, reads: 0, readMs: 0, asks: 0, answers: 0, answerMs: 0 };
	const causes = new Map<number, number>(), askedAt = new Map<number, number>();
	let wl!: Wland, queued = false;
	const key = (conn: number, surface: number) => `c${conn}s${surface}`;
	const schedule = () => { if (!queued) { queued = true; queueMicrotask(() => { queued = false; reconcile(); }); } };

	/** The element's size as wland set it: the program's window geometry. */
	const size = (h: Host) => { const { width, height } = h.v.element.style; return width.endsWith("px") && height.endsWith("px") ? { w: Math.round(px(width)), h: Math.round(px(height)) } : null; };

	// ---- sizes
	function ask(h: Host, to: { w: number; h: number }, send: () => number, maybe = false) {
		h.next = null;
		const token = send();
		if (!token) return;
		const asked = h.asked = { token, serial: causes.get(token) ?? -1, ...to };
		// (`maybe`: no configure comes of it when the program has been told that already)
		if (maybe && asked.serial < 0) setTimeout(() => { if (h.asked === asked && asked.serial < 0) answered(h); }, 1500);
		causes.delete(token);
		stats.asks++;
		askedAt.set(token, performance.now());
	}
	function wants(h: Host, to: { w: number; h: number }) {
		const cur = size(h);
		if (h.asked) { h.next = h.asked.w === to.w && h.asked.h === to.h ? null : to; return; }
		if (cur && cur.w === to.w && cur.h === to.h) return;
		ask(h, to, () => wl.engine.requestResize(h.v.conn, h.v.surface, to.w, to.h));
	}
	function answered(h: Host) {
		const t = askedAt.get(h.asked!.token);
		if (t !== undefined) { stats.answers++; stats.answerMs += performance.now() - t; askedAt.delete(h.asked!.token); }
		h.asked = null;
		if (h.next) { const n = h.next; h.next = null; wants(h, n); } else settled(h);
		contain(h);
	}
	/** Nothing asked is open: the frame takes the program's size. */
	function settled(h: Host) {
		const s = size(h), w = h.win;
		if (!w || !s || h.asked || h.live || !s.w || !s.h) return;
		const b = wm.bodySize(w);
		if (b.w !== s.w || b.h !== s.h) wm.fit(w, s, h.hold.right, h.hold.bottom);
	}

	/** The program's own surfaces are cut at the frame, with its round corners; its menus are not. */
	function contain(h: Host) {
		const w = h.win, origin = h.v.element.firstElementChild as HTMLElement | null;
		if (!w || !origin) return;
		const b = wm.bodySize(w), s = size(h), centre = (w.tile || w.full) && s;
		const ml = centre ? Math.max(0, (b.w - s.w) >> 1) : 0, mt = centre ? Math.max(0, (b.h - s.h) >> 1) : 0;
		h.v.element.style.margin = ml || mt ? `${mt}px 0 0 ${ml}px` : "";
		const r = w.tile === "max" || w.full ? 0 : 10;
		for (const c of origin.children as Iterable<HTMLElement>) {
			const ref = wl.view.surfaceOf(c);
			if (!ref || ref.role === ROLE_POPUP || !(c instanceof HTMLCanvasElement)) continue;
			const x = ml + px(origin.style.left) + px(c.style.left), y = mt + px(origin.style.top) + px(c.style.top), cw = px(c.style.width), ch = px(c.style.height);
			const rr = Math.max(0, x + cw - b.w), bb = Math.max(0, y + ch - b.h), bottom = y + ch >= b.h - 1;
			const bl = bottom && x <= 1 ? r : 0, br = bottom && x + cw >= b.w - 1 ? r : 0;
			const clip = `inset(${Math.max(0, -y)}px ${rr}px ${bb}px ${Math.max(0, -x)}px round 0 0 ${br}px ${bl}px)`;
			if (c.dataset.clip !== clip) { c.dataset.clip = clip; c.style.clipPath = clip; }
		}
	}
	/** Where the program's window is on the output, so that its menus stay on it. */
	function moved(h: Host) {
		const w = h.win;
		if (!w) return;
		const r = wm.rect(w), p = `${r.x},${r.y + (w.full ? 0 : BAR)}`;
		if (p !== h.pos) { h.pos = p; wl.engine.setWindowPosition(h.v.conn, h.v.surface, r.x, r.y + (w.full ? 0 : BAR)); }
	}
	/** The title bar takes the colour of the program's top edge: the frame and the program are one thing. */
	function tint(h: Host, soon = false) {
		const now = performance.now();
		if (!h.win || h.tintAt === Infinity || (!soon && now - h.tintAt < 1000)) return;
		h.tintAt = now;
		const c = wl.view.canvas(h.v.conn, h.v.surface), g = h.v.element.firstElementChild as HTMLElement | null;
		if (!c?.width || !g) return;
		// (a pixel inside the geometry, near its top left corner, where toolkits draw background)
		const k = c.width / (px(c.style.width) || c.width), sx = Math.round((-px(g.style.left) - px(c.style.left) + 3) * k), sy = Math.round((-px(g.style.top) - px(c.style.top) + 1) * k);
		probe.clearRect(0, 0, 1, 1);
		probe.drawImage(c, sx, sy, 1, 1, 0, 0, 1, 1);
		const [r, gr, b, a] = probe.getImageData(0, 0, 1, 1).data;
		if (a < 250) return;
		const t = `rgb(${r} ${gr} ${b})`;
		if (t === h.tint) return;
		h.tint = t;
		h.win.el.style.setProperty("--tint", t);
		h.win.el.classList.toggle("dark", r * 0.3 + gr * 0.59 + b * 0.11 < 128);
	}
	const probe = Object.assign(document.createElement("canvas"), { width: 1, height: 1 }).getContext("2d", { willReadFrequently: true })!;

	// ---- windows come and go
	function program(c: number): Promise<Conn> {
		let p = conns.get(c);
		if (!p) conns.set(c, p = vm.exec("conninfo", [String(c), ...(o.name ? [o.name] : [])], { user: "root" }).then((r) => { if (r.exitCode) throw new Error(r.stderr); return JSON.parse(r.stdout) as Conn; }));
		return p;
	}
	/** Its first picture is there: who is it, and does main.ts want it shown? */
	function open(h: Host) {
		h.wait = "asked";
		void program(h.v.conn).catch((e) => { o.log(`conninfo ${h.v.conn}: ${e}`); return null; }).then((c) => {
			if (hosts.get(h.v.key) !== h) return;
			const app = appId(h.v), how = o.mapped({ key: o.name + h.v.key, conn: c, app, parent: parentOf(h) !== null });
			if (how) return void show(h, c, how);
			h.wait = "held";
			if (c) held.set(h.v.key, c);
			const last = wm.lastSize(app);
			if (last) wants(h, last);
			hide(h, true);
		});
	}
	function hide(h: Host, on: boolean) { h.hiding.push(on); (on ? wl.wm.minimize : wl.wm.restore)(h.v.conn, h.v.surface); }
	const appId = (v: ViewWindow) => (v.appId || "window").split(".").pop()!.toLowerCase();
	const parentOf = (h: Host) => wm.wins.find((w) => w.id.startsWith(`${o.name}c${h.v.conn}s`) && !w.parent && hosts.has(w.id.slice(o.name.length))) ?? null;
	function show(h: Host, c: Conn | null, how: Exclude<Show, false>): Win {
		const { v } = h, s = size(h) ?? { w: 640, h: 420 }, parent = parentOf(h), app = appId(v);
		if (h.wait === "held" || v.minimized) hide(h, false);
		h.wait = "";
		v.element.style.visibility = "";
		const hooks = {
			resized: (b: { w: number; h: number }, live: boolean, edge: string) => { h.live = live; h.hold = { right: edge.includes("w"), bottom: edge.includes("n") }; wants(h, b); contain(h); if (!live && !h.asked) settled(h); },
			tiled: (t: Tile | null, b: { w: number; h: number }) => {
				h.live = false;
				const e = wl.engine, { conn, surface } = v;
				if (wl.view.window(conn, surface)?.maximized !== (t === "max")) e.setMaximized(conn, surface, t === "max");
				ask(h, b, () => e.setTiled(conn, surface, t && !h.win?.full ? SIDES[t] : 0, b.w, b.h), true);
				contain(h);
			},
			focused: () => { wl.view.raise(v.conn, v.surface); wl.input.focus(v.conn, v.surface); },
			blurred: () => { if (wl.input.focused(v.conn, v.surface)) wl.input.blur(); },
			visible: (on: boolean) => hide(h, !on),
			moved: () => { moved(h); contain(h); },
			close: () => wl.engine.close(v.conn, v.surface),
		};
		const win = h.win = wm.add({ id: o.name + v.key, app, title: o.title(app, v.title === v.key ? "" : v.title), body: s, content: v.element, parent, hooks, instead: how.instead });
		contain(h);
		moved(h);
		// The size this program's window had last time.
		const last = parent ? null : how.size ?? wm.lastSize(app);
		if (last && !win.tile && !(v.maxW && v.maxW === v.minW)) wants(h, last);
		if (how.tint) { win.el.style.setProperty("--tint", how.tint); win.el.classList.add("dark"); h.tintAt = Infinity; } else tint(h, true);
		if (c) {
			known.set(win, c);
			// (its program may say any text: only a name of an instruction set counts)
			const [says, aot] = c.window.split(" "), isa = [says, c.isa].find((i) => i in NAMES) ?? "";
			win.isa = isa;
			win.el.dataset.isa = isa;
			const b = win.bar.querySelector<HTMLElement>(".isa")!;
			b.hidden = !isa;
			b.dataset.isa = isa;
			b.textContent = NAMES[isa] ?? "";
			if (aot === "aot") b.textContent += " · wasm";
			wm.onchange();
		}
		o.onmap(win, c);
		return win;
	}
	function reconcile() {
		const listed = wl.view.windows(), keys = new Set(listed.map((v) => v.key));
		for (const h of hosts.values()) if (h.win && !keys.has(h.v.key)) { known.delete(h.win); wm.remove(h.win); h.win = null; }
		for (const v of listed) {
			const h = hosts.get(v.key);
			if (!h) continue;
			h.v = v;
			if (!h.win) { if (!h.wait && size(h)) open(h); continue; }
			const w = h.win;
			w.limits = { minW: v.minW, minH: v.minH, maxW: v.maxW, maxH: v.maxH };
			w.el.classList.toggle("fixed", !!v.maxW && v.maxW === v.minW && v.maxH === v.minH);
			const title = o.title(w.app, v.title === v.key ? "" : v.title);
			if (title !== w.title) wm.setTitle(w, title);
			if (v.fullscreen !== w.full) wm.setFull(w, v.fullscreen);
			if (!v.fullscreen && v.maximized !== (w.tile === "max") && !h.asked) wm.setTile(w, v.maximized ? "max" : null);
			contain(h);
		}
	}

	function onEvent(ev: WlEvent) {
		if (ev.type === "commit") {
			stats.commits++;
			const h = hosts.get(key(ev.conn, ev.root));
			if (!h) return;
			if (!h.win) return schedule();
			if (ev.role === ROLE_POPUP) return;
			contain(h);
			if (ev.surface === ev.root) queueMicrotask(() => { settled(h); tint(h); });
		} else if (ev.type === "configure") {
			if (!ev.cause) return;
			const h = hosts.get(key(ev.conn, ev.surface));
			if (h?.asked?.token === ev.cause) h.asked.serial = ev.serial;
			else { causes.set(ev.cause, ev.serial); if (causes.size > 64) causes.delete(causes.keys().next().value!); }
		} else if (ev.type === "acked") {
			const h = hosts.get(key(ev.conn, ev.surface)), a = h?.asked;
			// (an answer from before this request's own configure is one to an older request)
			if (h && a && a.serial >= 0 && ev.serial >= a.serial) queueMicrotask(() => { if (h.asked === a) answered(h); });
		} else if (ev.type === "minimize") {
			// The answer to this page's own request, which may be older than its last; or the program minimizes itself.
			const h = hosts.get(key(ev.conn, ev.surface)), i = h?.hiding.indexOf(ev.minimized) ?? -1;
			if (i >= 0) h!.hiding.splice(0, i + 1); else if (h?.win && ev.minimized) wm.minimize(h.win);
			// (a window that is still minimized for the compositor is not given the keyboard)
			if (!ev.minimized && h?.win && wm.focus === h.win && !wm.overview) wl.input.focus(ev.conn, ev.surface);
		} else if (ev.type === "disconnect") conns.delete(ev.conn);
		else if (ev.type === "open") bounds();
		else if (ev.type === "error") o.log(`wayland: ${ev.detail}`);
	}
	const bounds = () => { const a = wm.area; if (a.w && a.h) { wl.engine.setOutput(a.w, a.h); wl.engine.setBounds(a.w, a.h, a.w, a.h - BAR); } };

	wl = await createWland({
		container: o.output,
		wasm: new URL("./wland.wasm", import.meta.url),
		link: createStreamLink(vm.vsock!.listen(o.port) as never),
		buffers: {
			open: async (h: { kind: string; id: number }) => { stats.opens++; return shm.openId(h.id); },
			view: (f: ShmFile, offset: number, length: number) => { try { return f.inPlace ? f.views(offset, length) : null; } catch { return null; } },
			read: async (f: ShmFile, offset: number, dst: Uint8Array) => { const t = performance.now(); dst.set(await f.read(offset, dst.length)); stats.reads++; stats.readMs += performance.now() - t; },
			close: (f: ShmFile) => void f.close(),
		} as never,
		webgl: "never", // as many windows as you like: a page has 16 WebGL contexts
		decorations: "server",
		autoFocus: false,
		manageDisplay: false,
		shortcuts: { keys: false, drag: true },
		mount(v) { v.element.style.visibility = "hidden"; hosts.set(v.key, { v, win: null, wait: "", asked: null, next: null, hold: { right: false, bottom: false }, live: false, hiding: [], tint: "", tintAt: 0, pos: "" }); void program(v.conn).catch(() => {}); schedule(); },
		unmount(v) { v.element.remove(); const h = hosts.get(v.key); hosts.delete(v.key); held.delete(v.key); o.gone(o.name + v.key); if (h?.win) { known.delete(h.win); wm.remove(h.win); } },
		interactive(ev, p) {
			const w = hosts.get(key(ev.conn, ev.surface))?.win, edge = ev.type === "resize" ? EDGES[ev.edges] : null;
			if (!w || (ev.type === "resize" && !edge) || !wl.input.grab(p.pointerId).active) return true;
			if (edge) wm.startResize(w, edge, p); else wm.startMove(w, p);
			return true;
		},
		onWindowsChange: schedule,
		onFocusChange: () => {},
		onEvent,
	} as Parameters<typeof createWland>[0]);
	new ResizeObserver(bounds).observe(wm.space);
	bounds();
	// (a press on a program's surface leaves the page's focus on wland's keyboard sink)
	addEventListener("mousedown", (e) => { if (wl.view.surfaceOf(e.target as Element)) e.preventDefault(); }, true);

	return {
		wl, hosts, stats,
		conn: (w) => known.get(w),
		conns: () => Promise.all([...conns].map(async ([n, c]) => [n, await c] as [number, Conn])),
		show: (id, how) => { const k = id.slice(o.name.length), h = hosts.get(k); return h?.wait === "held" ? show(h, held.get(k) ?? null, how) : null; },
		thumb(w, canvas, maxW, maxH) {
			const h = hosts.get(w.id.slice(o.name.length)), c = h && wl.view.canvas(h.v.conn, h.v.surface), s = h && size(h);
			if (!c?.width || !s) return;
			const g = h.v.element.firstElementChild as HTMLElement, q = c.width / (px(c.style.width) || c.width), k = Math.min(maxW / s.w, maxH / s.h), d = devicePixelRatio;
			canvas.style.width = `${Math.round(s.w * k)}px`; canvas.style.height = `${Math.round(s.h * k)}px`;
			canvas.width = Math.round(s.w * k * d); canvas.height = Math.round(s.h * k * d);
			const ctx = canvas.getContext("2d")!;
			ctx.imageSmoothingQuality = "high";
			ctx.drawImage(c, (-px(g.style.left) - px(c.style.left)) * q, (-px(g.style.top) - px(c.style.top)) * q, s.w * q, s.h * q, 0, 0, canvas.width, canvas.height);
		},
	};
}
