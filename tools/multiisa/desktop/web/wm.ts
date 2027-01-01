// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Gabriel Perez <gabriel@garox.org>
// The desktop's window manager. It knows nothing of Linux: a window is a frame around an element, and its client (wl.ts)
// is asked through hooks to resize, focus, hide and close. A window floats at a geometry of its own, or is in a tile.
// - Tiles are cut by one vertical and one horizontal seam (`seam`), shared: dragging the edge between two tiled
//   windows moves the seam, so both follow.
// - Moves and resizes are magnetic: an edge near another window's edge, or the workspace's, goes there.
// - The frame follows the pointer at once; the client's content follows when the program has drawn it (wl.ts).
export type Tile = "l" | "r" | "tl" | "tr" | "bl" | "br" | "max";
export interface Rect { x: number; y: number; w: number; h: number }
export interface Hooks {
	/** The body has this size now (while resizing: `live`), its `edge` moved; the client asks its program for it. */
	resized(body: { w: number; h: number }, live: boolean, edge: string): void;
	/** Maximized or in a tile (its outer sides are the screen's), or floating again. */
	tiled(tile: Tile | null, body: { w: number; h: number }): void;
	focused(): void;
	blurred(): void;
	/** Shown, or hidden (minimized). */
	visible(on: boolean): void;
	moved(): void;
	close(): void;
}
export interface Win {
	id: string;
	/** The program, for the dock's grouping and the remembered geometry. */
	app: string;
	isa: string;
	title: string;
	el: HTMLElement;
	bar: HTMLElement;
	body: HTMLElement;
	/** Its floating geometry, frame included. */
	g: Rect;
	tile: Tile | null;
	min: boolean;
	full: boolean;
	/** Another window of the same program that this one belongs to (a dialog). */
	parent: Win | null;
	/** Smallest and largest body the program takes (0: no limit). */
	limits: { minW: number; minH: number; maxW: number; maxH: number };
	hooks: Hooks;
}

export const BAR = 36, GAP = 8, MAGNET = 12, MIN_W = 180, MIN_H = 90;
const TILES: Record<Tile, [number, number, number, number]> = { l: [0, 0, 1, 2], r: [1, 0, 2, 2], tl: [0, 0, 1, 1], tr: [1, 0, 2, 1], bl: [0, 1, 1, 2], br: [1, 1, 2, 2], max: [0, 0, 2, 2] };
/** `total` in equal parts, but none below its `min`: the others then share what is left. */
export function share(total: number, min: number[]): number[] {
	const fixed = new Set<number>();
	for (;;) {
		const each = (total - [...fixed].reduce((s, i) => s + min[i], 0)) / Math.max(1, min.length - fixed.size), low = min.findIndex((m, i) => !fixed.has(i) && m > each);
		if (low < 0) return min.map((m, i) => (fixed.has(i) ? m : each));
		fixed.add(low);
	}
}
const clamp = (v: number, lo: number, hi: number) => Math.max(lo, Math.min(hi, v));
const h = (cls: string, html = "") => { const d = document.createElement("div"); d.className = cls; d.innerHTML = html; return d; };

export class WM {
	/** Bottom to top. */
	wins: Win[] = [];
	focus: Win | null = null;
	seam = { x: 0.5, y: 0.5 };
	overview = false;
	onchange: () => void = () => {};
	private preview: HTMLElement;
	private z = 10;
	constructor(readonly space: HTMLElement, private dockRect: (w: Win) => DOMRect | null) {
		this.preview = h("tile-preview");
		space.append(this.preview);
		new ResizeObserver(() => this.layout()).observe(space);
	}

	get area(): Rect { return { x: 0, y: 0, w: this.space.clientWidth, h: this.space.clientHeight }; }
	tileRect(t: Tile): Rect {
		const a = this.area;
		if (t === "max") return a;
		const xs = [GAP, Math.round(a.w * this.seam.x), a.w - GAP], ys = [GAP, Math.round(a.h * this.seam.y), a.h - GAP];
		const [l, tp, r, b] = TILES[t];
		const x = xs[l] + (l === 1 ? GAP / 2 : 0), y = ys[tp] + (tp === 1 ? GAP / 2 : 0);
		return { x, y, w: xs[r] - (r === 1 ? GAP / 2 : 0) - x, h: ys[b] - (b === 1 ? GAP / 2 : 0) - y };
	}
	rect(w: Win): Rect { return w.full ? this.area : w.tile ? this.tileRect(w.tile) : w.g; }
	bodySize(w: Win) { const r = this.rect(w); return { w: r.w, h: r.h - (w.full ? 0 : BAR) }; }

	add(o: { id: string; app: string; title: string; body: { w: number; h: number }; content: HTMLElement; hooks: Hooks; parent?: Win | null; instead?: Win | null }): Win {
		const el = h("win"), bar = h("bar", `<span class="ico"></span><span class="title"></span><button class="isa" hidden></button><span class="btns"><button class="min" aria-label="Minimize"></button><button class="max" aria-label="Maximize"></button><button class="close" aria-label="Close"></button></span>`), body = h("body");
		body.append(o.content);
		el.dataset.app = o.app;
		el.append(bar, body);
		for (const e of ["n", "s", "e", "w", "ne", "nw", "se", "sw"]) { const r = h(`edge ${e}`); r.dataset.edge = e; el.append(r); }
		const w: Win = { id: o.id, app: o.app, isa: "", title: o.title, el, bar, body, g: { x: 0, y: 0, w: o.body.w, h: o.body.h + BAR }, tile: null, min: false, full: false, parent: o.parent ?? null, limits: { minW: 0, minH: 0, maxW: 0, maxH: 0 }, hooks: o.hooks };
		const was = o.instead && this.wins.includes(o.instead) ? o.instead : null;
		Object.assign(w.g, was ? { x: was.g.x, y: was.g.y } : this.place(w));
		this.space.append(el);
		this.wins.push(w);
		this.bind(w);
		this.setTitle(w, o.title);
		this.draw(w);
		if (was) {
			// Where the window it takes over from was, in its tile, and with the focus only if that had it.
			const { focus } = this;
			this.wins.splice(this.wins.indexOf(was), 1);
			was.el.remove();
			if (this.focus === was) this.focus = null;
			w.tile = was.tile;
			w.min = was.min;
			el.classList.toggle("hidden", w.min);
			if (!w.tile) Object.assign(w.g, this.inside(w.g));
			this.draw(w);
			if (focus === was || !focus) this.activate(w); else { el.style.zIndex = was.el.style.zIndex; this.onchange(); }
			if (w.tile) w.hooks.tiled(w.tile, this.bodySize(w));
			if (this.overview) this.expose();
			return w;
		}
		el.animate([{ opacity: 0, scale: 0.96 }, { opacity: 1, scale: 1 }], { duration: 160, easing: "cubic-bezier(.2,.9,.3,1)" });
		this.activate(w);
		return w;
	}
	/** The nearest place where all of it is on the workspace. */
	private inside(r: Rect) { const a = this.area; return { x: Math.round(clamp(r.x, GAP, Math.max(GAP, a.w - r.w - GAP))), y: Math.round(clamp(r.y, GAP, Math.max(GAP, a.h - r.h - GAP))) }; }
	/** Where a new window goes: a dialog over its program's window; else where this program's last one was, if that is free; else the emptiest spot. */
	private place(w: Win): { x: number; y: number } {
		const a = this.area, { w: ww, h: wh } = w.g;
		const fit = (x: number, y: number) => this.inside({ x, y, w: ww, h: wh });
		if (w.parent) { const p = this.rect(w.parent); return fit(p.x + (p.w - ww) / 2, p.y + (p.h - wh) / 3); }
		const others = this.wins.filter((o) => !o.min).map((o) => this.rect(o));
		const covered = (p: { x: number; y: number }) => others.reduce((s, r) => s + Math.max(0, Math.min(p.x + ww, r.x + r.w) - Math.max(p.x, r.x)) * Math.max(0, Math.min(p.y + wh, r.y + r.h) - Math.max(p.y, r.y)), 0);
		const last = this.remembered(w.app);
		if (last && covered(fit(last.x, last.y)) === 0) return fit(last.x, last.y);
		// The middle first, then beside each window there is, then a grid: the first with the least covered.
		const c = [fit((a.w - ww) / 2, (a.h - wh) / 2.4)];
		for (const r of others) c.push(fit(r.x + r.w + GAP, r.y), fit(r.x - ww - GAP, r.y), fit(r.x, r.y + r.h + GAP), fit(r.x, r.y - wh - GAP), fit(r.x + 36, r.y + 36));
		for (let i = 0; i <= 4; i++) for (let j = 0; j <= 4; j++) c.push(fit((a.w - ww) * i / 4, (a.h - wh) * j / 4));
		let best = c[0], bc = Infinity;
		for (const p of c) {
			// Exactly over another window it would hide it.
			const v = covered(p) + (others.some((r) => Math.abs(r.x - p.x) < 24 && Math.abs(r.y - p.y) < 24) ? 1e7 : 0);
			if (v < bc - 1) { bc = v; best = p; }
		}
		return best;
	}
	private remembered(app: string): Rect | null { try { return JSON.parse(localStorage.getItem(`win:${app}`) ?? "null"); } catch { return null; } }
	/** The size this program's window had when it was last floating here. */
	lastSize(app: string): { w: number; h: number } | null { const g = this.remembered(app); return g && { w: g.w, h: g.h - BAR }; }
	private remember(w: Win) { if (!w.parent) try { localStorage.setItem(`win:${w.app}`, JSON.stringify(w.g)); } catch { /* private mode */ } }

	/** The window is gone. */
	remove(w: Win) {
		const i = this.wins.indexOf(w);
		if (i < 0) return;
		this.wins.splice(i, 1);
		for (const d of this.wins) if (d.parent === w) d.parent = null; // (or neither the dock nor the switcher would have it)
		this.fulls();
		const { el } = w;
		el.style.pointerEvents = "none";
		el.animate([{ opacity: 1, scale: 1 }, { opacity: 0, scale: 0.97 }], { duration: 110, easing: "ease-in", fill: "forwards" }).finished.finally(() => el.remove());
		if (this.focus === w) { this.focus = null; const p = w.parent; this.activate(p && this.wins.includes(p) ? p : this.top()); }
		if (this.overview) this.expose();
		this.onchange();
	}
	top(): Win | null { return this.wins.findLast((w) => !w.min) ?? null; }

	/** The dock is away while a window is in full screen. */
	private fulls() { document.body.classList.toggle("has-full", this.wins.some((o) => o.full && !o.min)); }
	activate(w: Win | null) {
		if (w && !this.wins.includes(w)) return; // (its program ended while its picture was still up)
		const was = this.focus;
		if (w?.min) this.unminimize(w);
		this.focus = w;
		if (w) {
			this.wins.splice(this.wins.indexOf(w), 1);
			this.wins.push(w);
			// A program's dialogs stay over its window.
			for (const d of this.wins.filter((o) => o.parent === w)) { this.wins.splice(this.wins.indexOf(d), 1); this.wins.push(d); }
			for (const o of this.wins) o.el.style.zIndex = String(++this.z);
		}
		if (was !== w) { was?.el.classList.remove("focus"); if (was && this.wins.includes(was)) was.hooks.blurred(); }
		if (w) { w.el.classList.add("focus"); w.hooks.focused(); }
		this.onchange();
	}
	setTitle(w: Win, t: string) { w.title = t; w.bar.querySelector(".title")!.textContent = t; w.bar.title = ""; this.onchange(); }

	private draw(w: Win) {
		const r = this.rect(w), s = w.el.style;
		s.translate = `${r.x}px ${r.y}px`;
		s.width = `${r.w}px`;
		s.height = `${r.h}px`;
		w.el.classList.toggle("maxed", w.tile === "max" || w.full);
		w.el.classList.toggle("full", w.full);
		w.el.classList.toggle("tiled", !!w.tile && w.tile !== "max");
		w.hooks.moved();
	}
	/** The workspace changed: tiles follow, floating windows stay reachable. */
	layout() {
		const a = this.area;
		if (!a.w || !a.h) return;
		for (const w of this.wins) {
			if (!w.tile && !w.full) { w.g.x = clamp(w.g.x, 60 - w.g.w, a.w - 60); w.g.y = clamp(w.g.y, 0, Math.max(0, a.h - BAR)); }
			this.draw(w);
			if (w.tile || w.full) w.hooks.tiled(w.tile, this.bodySize(w));
		}
		if (this.overview) this.expose();
	}
	/** The program chose its own size (not while it is in a tile): the frame takes it. `right`, `bottom`: the side that stays. */
	fit(w: Win, body: { w: number; h: number }, right = false, bottom = false) {
		if (w.tile || w.full) return;
		const n = { w: body.w, h: body.h + BAR };
		if (right) w.g.x += w.g.w - n.w;
		if (bottom) w.g.y += w.g.h - n.h;
		Object.assign(w.g, n);
		this.draw(w);
	}
	setTile(w: Win, t: Tile | null, animate = true) {
		if (w.tile === t) return;
		if (!w.tile) this.remember(w);
		w.tile = t;
		if (animate) this.glide(w);
		this.draw(w);
		w.hooks.tiled(t, this.bodySize(w));
		this.onchange();
	}
	setFull(w: Win, on: boolean) {
		if (w.full === on) return;
		w.full = on;
		this.draw(w);
		this.fulls();
		w.hooks.tiled(w.tile, this.bodySize(w));
		this.onchange();
	}
	/** Geometry changes move for a moment instead of jumping. */
	private glide(w: Win) {
		w.el.classList.add("glide");
		setTimeout(() => w.el.classList.remove("glide"), 220);
	}
	toggleMax(w: Win) { this.setTile(w, w.tile === "max" ? null : "max"); }

	minimize(w: Win) {
		if (w.min) return;
		w.min = true;
		this.fulls();
		for (const d of this.wins) if (d.parent === w) this.minimize(d);
		const t = this.toDock(w);
		const a = w.el.animate([{ translate: w.el.style.translate, scale: 1, opacity: 1 }, { ...t, opacity: 0 }], { duration: 230, easing: "cubic-bezier(.5,0,.75,.3)" });
		a.finished.catch(() => {}).finally(() => { if (w.min) { w.el.classList.add("hidden"); w.hooks.visible(false); } });
		if (this.focus === w) { this.focus = null; w.el.classList.remove("focus"); w.hooks.blurred(); this.activate(this.top()); }
		this.onchange();
	}
	private unminimize(w: Win) {
		w.min = false;
		this.fulls();
		w.el.classList.remove("hidden");
		w.hooks.visible(true);
		const t = this.toDock(w);
		w.el.animate([{ ...t, opacity: 0 }, { translate: w.el.style.translate, scale: 1, opacity: 1 }], { duration: 230, easing: "cubic-bezier(.2,.8,.2,1)" });
		for (const d of this.wins) if (d.parent === w && d.min) this.unminimize(d);
	}
	private toDock(w: Win) {
		const d = this.dockRect(w), s = this.space.getBoundingClientRect(), r = this.rect(w);
		const cx = d ? d.x + d.width / 2 - s.x : r.x + r.w / 2, cy = d ? d.y + d.height / 2 - s.y : s.height;
		return { translate: `${cx - r.w / 2}px ${cy - r.h / 2}px`, scale: 0.08 };
	}

	// ---- the pointer
	private bind(w: Win) {
		w.el.addEventListener("pointerdown", () => { if (!this.overview && this.focus !== w) this.activate(w); }, true);
		w.bar.addEventListener("pointerdown", (e) => { if (e.button === 0 && !(e.target as Element).closest("button")) this.startMove(w, e); });
		w.bar.addEventListener("dblclick", (e) => { if (!(e.target as Element).closest("button")) this.toggleMax(w); });
		w.bar.addEventListener("mousedown", (e) => e.preventDefault()); // the keyboard stays with the program
		for (const r of w.el.querySelectorAll<HTMLElement>(".edge")) {
			r.addEventListener("pointerdown", (e) => { if (e.button === 0) this.startResize(w, r.dataset.edge!, e); });
			r.addEventListener("mousedown", (e) => e.preventDefault());
		}
		const on = (c: string, f: () => void) => w.bar.querySelector(c)!.addEventListener("click", f);
		on(".min", () => this.minimize(w));
		on(".max", () => this.toggleMax(w));
		on(".close", () => w.hooks.close());
	}
	/** Follow a pointer until it is let go; Escape gives up. */
	private track(e: { pointerId: number; clientX: number; clientY: number }, cursor: string, move: (x: number, y: number, ev: PointerEvent) => void, end: (cancelled: boolean) => void) {
		// A shield over everything: no program sees the pointer meanwhile, and the cursor stays. Not before it has moved:
		// a press and release on it would be no click (nor a double click) of what is below.
		const shield = h("shield");
		shield.style.cursor = cursor;
		let last: PointerEvent | null = null, raf = 0;
		const flush = () => { raf = 0; if (last) { const l = last; last = null; move(l.clientX, l.clientY, l); } };
		const onMove = (ev: PointerEvent) => { if (ev.pointerId !== e.pointerId) return; if (!shield.isConnected && Math.hypot(ev.clientX - e.clientX, ev.clientY - e.clientY) >= 4) document.body.append(shield); last = ev; raf ||= requestAnimationFrame(flush); };
		const stop = (cancelled: boolean) => {
			cancelAnimationFrame(raf);
			if (!cancelled) flush();
			removeEventListener("pointermove", onMove, true); removeEventListener("pointerup", onUp, true); removeEventListener("pointercancel", onCancel, true); removeEventListener("keydown", onKey, true);
			shield.remove();
			end(cancelled);
		};
		const onUp = (ev: PointerEvent) => { if (ev.pointerId === e.pointerId) stop(false); };
		const onCancel = (ev: PointerEvent) => { if (ev.pointerId === e.pointerId) stop(true); };
		const onKey = (ev: KeyboardEvent) => { if (ev.key === "Escape") { ev.preventDefault(); ev.stopPropagation(); stop(true); } };
		addEventListener("pointermove", onMove, true); addEventListener("pointerup", onUp, true); addEventListener("pointercancel", onCancel, true); addEventListener("keydown", onKey, true);
	}
	/** The lines a dragged edge is drawn to: the workspace's and the other windows' (beside them with the gap, and in line with them). */
	private lines(w: Win) {
		const a = this.area, xs = [GAP, a.w - GAP, a.w / 2], ys = [GAP, a.h - GAP];
		for (const o of this.wins) {
			if (o === w || o.min) continue;
			const r = this.rect(o);
			xs.push(r.x, r.x + r.w, r.x - GAP, r.x + r.w + GAP);
			ys.push(r.y, r.y + r.h, r.y - GAP, r.y + r.h + GAP);
		}
		return { xs, ys };
	}
	private static near(v: number, lines: number[]) { let b = v, d = MAGNET; for (const l of lines) if (Math.abs(l - v) < d) { d = Math.abs(l - v); b = l; } return b; }
	private tileAt(x: number, y: number): Tile | null {
		const s = this.space.getBoundingClientRect(), px = x - s.x, py = y - s.y, edge = 14, corner = s.height * 0.22;
		const side = px <= edge ? "l" : px >= s.width - edge ? "r" : null;
		if (side) return py < corner ? (`t${side}` as Tile) : py > s.height - corner ? (`b${side}` as Tile) : side;
		return py <= 4 ? "max" : null;
	}
	startMove(w: Win, e: { pointerId: number; clientX: number; clientY: number }) {
		if (w.full) return;
		this.activate(w);
		const g0 = { ...w.g }, tile0 = w.tile, r0 = this.rect(w), lines = this.lines(w);
		let ox = e.clientX - r0.x, oy = e.clientY - r0.y, moving = false, target: Tile | null = null;
		this.track(e, "default", (x, y, ev) => {
			if (!moving) {
				if (Math.hypot(x - e.clientX, y - e.clientY) < 4) return;
				moving = true;
				w.el.classList.add("moving");
				// Out of its tile: its own size again, held at the same place along the title bar.
				if (w.tile) { ox = (ox / r0.w) * w.g.w; oy = Math.min(oy, BAR - 4); this.setTile(w, null, false); }
			}
			let nx = x - ox, ny = y - oy;
			if (!ev.altKey) {
				const l = WM.near(nx, lines.xs), r = WM.near(nx + w.g.w, lines.xs) - w.g.w, t = WM.near(ny, lines.ys), b = WM.near(ny + w.g.h, lines.ys) - w.g.h;
				nx = l !== nx ? l : r; ny = t !== ny ? t : b;
			}
			w.g.x = Math.round(nx); w.g.y = Math.round(clamp(ny, 0, this.area.h - BAR));
			this.draw(w);
			target = this.tileAt(x, y);
			this.showPreview(target, w);
		}, (cancelled) => {
			w.el.classList.remove("moving");
			this.showPreview(null, w);
			if (cancelled && moving) { w.g = g0; this.glide(w); this.draw(w); if (tile0) this.setTile(w, tile0); return; }
			if (!moving) return;
			if (target) { w.g = { ...g0 }; this.setTile(w, target); } else this.remember(w);
			this.onchange();
		});
	}
	private showPreview(t: Tile | null, w: Win) {
		const p = this.preview;
		p.classList.toggle("on", !!t);
		if (!t) return;
		const r = this.tileRect(t);
		p.style.cssText = `translate:${r.x}px ${r.y}px;width:${r.w}px;height:${r.h}px;z-index:${Number(w.el.style.zIndex) - 1}`;
	}
	startResize(w: Win, edge: string, e: { pointerId: number; clientX: number; clientY: number }) {
		if (w.full || w.tile === "max") return;
		this.activate(w);
		const cursor = `${edge}-resize`, r0 = { ...this.rect(w) }, seam0 = { ...this.seam }, a = this.area;
		if (w.tile) {
			// The seam moves, and every window beside it. The outer sides are the workspace's.
			const [l, t, r, b] = TILES[w.tile], sx = (edge.includes("e") && r === 1) || (edge.includes("w") && l === 1), sy = (edge.includes("s") && b === 1) || (edge.includes("n") && t === 1);
			if (!sx && !sy) return;
			const set = (live: boolean) => { for (const o of this.wins) if (o.tile && o.tile !== "max") { this.draw(o); o.hooks.resized(this.bodySize(o), live, ""); } };
			this.track(e, cursor, (x, y) => {
				if (sx) this.seam.x = clamp(seam0.x + (x - e.clientX) / a.w, 0.2, 0.8);
				if (sy) this.seam.y = clamp(seam0.y + (y - e.clientY) / a.h, 0.2, 0.8);
				if (sx && Math.abs(this.seam.x - 0.5) * a.w < MAGNET) this.seam.x = 0.5;
				if (sy && Math.abs(this.seam.y - 0.5) * a.h < MAGNET) this.seam.y = 0.5;
				set(true);
			}, (cancelled) => { if (cancelled) this.seam = seam0; set(false); });
			return;
		}
		const lines = this.lines(w), lim = w.limits;
		const minW = Math.max(MIN_W, lim.minW), minH = Math.max(MIN_H, lim.minH + BAR), maxW = lim.maxW || Infinity, maxH = lim.maxH ? lim.maxH + BAR : Infinity;
		this.track(e, cursor, (x, y, ev) => {
			const dx = x - e.clientX, dy = y - e.clientY, near = ev.altKey ? (v: number) => v : WM.near;
			if (edge.includes("e")) w.g.w = Math.round(clamp(near(r0.x + r0.w + dx, lines.xs) - r0.x, minW, maxW));
			if (edge.includes("s")) w.g.h = Math.round(clamp(near(r0.y + r0.h + dy, lines.ys) - r0.y, minH, maxH));
			if (edge.includes("w")) { w.g.w = Math.round(clamp(r0.x + r0.w - near(r0.x + dx, lines.xs), minW, maxW)); w.g.x = r0.x + r0.w - w.g.w; }
			if (edge.includes("n")) { w.g.h = Math.round(clamp(r0.y + r0.h - near(Math.max(0, r0.y + dy), lines.ys), minH, maxH)); w.g.y = r0.y + r0.h - w.g.h; }
			this.draw(w);
			w.hooks.resized(this.bodySize(w), true, edge);
		}, (cancelled) => {
			if (cancelled) { w.g = r0; this.glide(w); this.draw(w); }
			w.hooks.resized(this.bodySize(w), false, edge);
			this.remember(w);
		});
	}

	// ---- arrangements
	/** The keyboard's tiling: a direction takes the window to that half, a second one across it to the corner. */
	push(w: Win, d: "left" | "right" | "up" | "down") {
		const t = w.tile;
		const next: Record<string, Partial<Record<string, Tile | null>>> = {
			left: { r: null, tr: "tl", br: "bl", "": "l", max: "l", tl: "tl", bl: "bl", l: "l" },
			right: { l: null, tl: "tr", bl: "br", "": "r", max: "r", tr: "tr", br: "br", r: "r" },
			up: { l: "tl", r: "tr", bl: "l", br: "r", tl: "max", tr: "max", "": "max", max: "max" },
			down: { l: "bl", r: "br", tl: "l", tr: "r", max: null },
		};
		const n = next[d][t ?? ""];
		if (n === undefined) { if (d === "down") this.minimize(w); return; }
		this.setTile(w, n);
	}
	/** Every window in a column of its own ISA, stacked evenly: which program runs as what, at a glance. */
	byIsa(order: string[]) {
		const shown = this.wins.filter((w) => !w.min && !w.parent && !w.full), cols = order.map((i) => shown.filter((w) => w.isa === i)).filter((c) => c.length);
		const a = this.area, cw = (a.w - GAP * (cols.length + 1)) / Math.max(1, cols.length);
		cols.forEach((c, i) => {
			const least = c.map((w) => (w.limits.minH || 80) + BAR), room = a.h - GAP * (c.length + 1);
			// More than fit, even at their smallest: they overlap evenly, the last one ending where the column does.
			const over = least.reduce((s, m) => s + m, 0) > room, hs = over ? least : share(room, least);
			let y = GAP;
			c.forEach((w, j) => {
				w.tile = null;
				this.glide(w);
				w.g = { x: Math.round(GAP + i * (cw + GAP)), y: Math.round(over ? GAP + (j * Math.max(0, a.h - 2 * GAP - hs[c.length - 1])) / Math.max(1, c.length - 1) : y), w: Math.round(cw), h: Math.round(hs[j]) };
				y += hs[j] + GAP;
				this.draw(w);
				w.hooks.tiled(null, this.bodySize(w));
			});
		});
		this.onchange();
	}
	/** Overview: every window at once, live, none over another. */
	setOverview(on: boolean) {
		if (this.overview === on) return;
		this.overview = on;
		document.body.classList.toggle("overview", on);
		if (on) this.expose();
		else for (const w of this.wins) { w.el.style.scale = ""; w.el.querySelector(".pick")?.remove(); this.draw(w); }
		this.onchange();
	}
	private expose() {
		const list = this.wins.filter((w) => !w.min).sort((p, q) => { const a = this.rect(p), b = this.rect(q); return a.y + a.h / 2 - (b.y + b.h / 2) || a.x - b.x; });
		const a = this.area, top = 84, pad = 28, n = list.length;
		if (!n) return;
		// The number of rows that leaves the windows largest.
		let best = { s: 0, rows: [] as Win[][] };
		for (let k = 1; k <= Math.min(n, 4); k++) {
			const rows: Win[][] = Array.from({ length: k }, () => []);
			list.forEach((w, i) => rows[Math.floor((i * k) / n)].push(w));
			for (const r of rows) r.sort((p, q) => this.rect(p).x + this.rect(p).w / 2 - this.rect(q).x - this.rect(q).w / 2);
			const s = Math.min(0.92, ...rows.map((r) => (a.w - pad * (r.length + 1)) / r.reduce((t, w) => t + this.rect(w).w, 0)), (a.h - top - pad * (k + 1)) / rows.reduce((t, r) => t + Math.max(...r.map((w) => this.rect(w).h)), 0));
			if (s > best.s) best = { s, rows };
		}
		const hs = best.rows.map((r) => Math.max(...r.map((w) => this.rect(w).h)) * best.s);
		let y = top + (a.h - top - hs.reduce((p, q) => p + q, 0) - pad * (hs.length - 1)) / 2;
		best.rows.forEach((r, i) => {
			let x = (a.w - r.reduce((t, w) => t + this.rect(w).w * best.s, 0) - pad * (r.length - 1)) / 2;
			for (const w of r) {
				const q = this.rect(w), sw = q.w * best.s, sh = q.h * best.s;
				// (scale is about the middle)
				w.el.style.translate = `${x + sw / 2 - q.w / 2}px ${y + (hs[i] - sh) / 2 + sh / 2 - q.h / 2}px`;
				w.el.style.scale = String(best.s);
				if (!w.el.querySelector(".pick")) {
					const p = h("pick");
					p.onclick = () => { this.setOverview(false); this.activate(w); };
					w.el.append(p);
				}
				x += sw + pad;
			}
			y += hs[i] + pad;
		});
	}
}
