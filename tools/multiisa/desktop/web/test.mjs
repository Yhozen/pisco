// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Gabriel Perez <gabriel@garox.org>
// The checks of `drive.mjs SITE MODULES test`: the page is used with the mouse and the keyboard, and what came of it is
// read from the page's windows and from the guest. Each check says one line; the first that fails ends the run.
import assert from "node:assert/strict";
import { request } from "node:http";

const ISAS = ["x86_64", "aarch64", "riscv64"], APPS = ["terminal", "files", "editor", "calculator", "pictures", "tasks"];

export default async function test({ page, open, until, guest, wait, port }) {
	/** The windows, bottom to top: where they are on the screen, and the size their program has drawn. */
	const wins = () => page.evaluate(() => __desk.wm.wins.map((w) => { const r = __desk.wm.rect(w), b = __desk.wm.bodySize(w), v = w.body.firstElementChild.style; return { id: w.id, app: w.app, isa: w.isa, tile: w.tile, min: w.min, focus: __desk.wm.focus === w, ...r, body: [b.w, b.h], drawn: [Math.round(parseFloat(v.width)), Math.round(parseFloat(v.height))] }; }));
	const win = async (app) => (await wins()).findLast((w) => w.app === app);
	const near = (a, b, d, what) => assert(Math.abs(a - b) <= d, `${what}: ${a}, not ${b}`);
	const drag = async (x, y, to, { drop = true } = {}) => { await page.mouse.move(x, y); await page.mouse.down(); await page.mouse.move(x + (to[0] - x) / 2, y + (to[1] - y) / 2, { steps: 4 }); await page.mouse.move(...to, { steps: 4 }); await wait(50); if (drop) await page.mouse.up(); };
	/** The program has drawn the size its frame has (a terminal: in whole cells). */
	const follows = (app, cell = 1) => until(([app, cell]) => { const w = __desk.wm.wins.findLast((w) => w.app === app), b = __desk.wm.bodySize(w), v = w.body.firstElementChild.style; return Math.abs(b.w - parseFloat(v.width)) < cell && Math.abs(b.h - parseFloat(v.height)) < cell; }, [app, cell], 8000);
	const activate = (id) => page.evaluate((id) => __desk.wm.activate(__desk.wm.wins.find((w) => w.id === id)), id);
	const overlap = (a, b) => Math.min(a.x + a.w, b.x + b.w) - Math.max(a.x, b.x) > 1 && Math.min(a.y + a.h, b.y + b.h) - Math.max(a.y, b.y) > 1;
	let t = performance.now();
	const ok = (what) => { console.log(`ok   ${what} (${((performance.now() - t) / 1000).toFixed(1)} s)`); t = performance.now(); };

	// ---- the server, asked wrongly, goes on; the page takes no HTML from its address
	await open(`open=${encodeURIComponent('"><img/src/onerror=window.bad=1>')}:terminal`);
	const ask = (path, range) => new Promise((done, no) => { const r = request({ port, path, headers: range ? { range } : {} }, (a) => { a.resume(); done(a.statusCode); }); r.on("error", no); r.end(); });
	assert.deepEqual([await ask("/%"), await ask("//"), await ask("/config.json", "bytes=2-1"), await ask("/..%2f..%2fetc/passwd"), await ask("/config.json", "bytes=0-1")], [404, 404, 416, 404, 206]);
	await until(() => __desk.timings.opened);
	assert(await page.evaluate(() => !window.bad && !document.querySelector("#dock img")), "HTML from the address is in the page");
	ok("wrong requests and a wrong address");

	await open("");
	await until(() => __desk.timings.opened, null, 60000);
	await until(() => __desk.wm.wins.length === 2 && __desk.wm.wins.every((w) => __desk.desk.conn(w)));
	ok(`two windows, ${JSON.stringify(await page.evaluate(() => __desk.timings))}`);

	assert.deepEqual((await guest(ISAS.map((i) => `on ${i} uname -m`).join(";"))).trim().split("\n"), ISAS);
	const owners = (await guest("for p in /proc/[0-9]*; do case $(readlink $p/exe) in *foot|*mousepad|*galculator|*pcmanfm|*gpicview|*htop) stat -c %U $p;; esac; done | sort | uniq -c", "root")).trim().split("\n");
	assert(owners.length === 1 && /^\s*\d+ player$/.test(owners[0]), `the programs are run by ${owners}`);
	ok("one kernel runs three instruction sets, nothing of it as root");

	// ---- the keyboard
	let term = await win("foot");
	await page.mouse.click(term.x + term.w - 60, term.y + 200);
	assert((await win("foot")).focus, "a click gives the focus");
	await page.keyboard.type("echo typed-$(uname -m) > /tmp/typed\n", { delay: 10 });
	await wait(700);
	assert.equal((await guest("cat /tmp/typed")).trim(), "typed-riscv64");
	ok("typing reaches the program");

	// ---- moving, tiles, the seam
	await drag(term.x + 200, term.y + 18, [term.x + 260, term.y + 58]);
	let now = await win("foot");
	near(now.x, term.x + 60, 13, "x"); near(now.y, term.y + 40, 13, "y");
	await drag(now.x + 200, now.y + 18, [2, 400]);
	assert.equal((await win("foot")).tile, "l");
	await page.click(`.app[data-app="editor"]`);
	const ed = await win("mousepad");
	await drag(ed.x + 300, ed.y + 18, [1438, 400]);
	assert.equal((await win("mousepad")).tile, "r");
	await follows("mousepad"); await follows("foot", 20);
	now = await win("foot");
	await drag(now.x + now.w + 3, 400, [560, 400]);
	const [l, r] = [await win("foot"), await win("mousepad")];
	near(l.x + l.w, 556, 8, "the seam"); near(r.x, l.x + l.w + 8, 1, "the other side of it");
	await follows("mousepad"); await follows("foot", 20);
	ok("move, tile on both sides, one seam sizes both programs");
	await drag(l.x + 200, l.y + 18, [500, 200]);
	now = await win("foot");
	assert.equal(now.tile, null); near(now.w, term.w, 20, "its width from before the tile");
	await page.mouse.dblclick(now.x + 200, now.y + 18);
	assert.equal((await win("foot")).tile, "max");
	await follows("foot", 20);
	await page.mouse.dblclick(400, 18);
	near((await win("foot")).w, term.w, 20, "its width from before it was maximized");
	await follows("foot", 20);
	await wait(300); // (it glides there)
	now = await win("foot");
	await drag(now.x + now.w + 2, now.y + now.h + 2, [now.x + now.w - 122, now.y + now.h - 82]);
	await follows("foot", 1);
	near((await win("foot")).w, now.w - 120, 20, "its new width");
	now = await win("foot");
	await drag(now.x + 200, now.y + 18, [700, 500], { drop: false });
	await page.keyboard.press("Escape"); await page.mouse.up();
	near((await win("foot")).x, now.x, 0, "Escape puts it back");
	ok("maximize, restore, resize, Escape");

	// ---- minimize, the switcher, the overview
	await page.click('.app[data-app="terminal"]');
	assert((await win("foot")).min); assert((await win("mousepad")).focus);
	await page.click('.app[data-app="terminal"]');
	assert((await win("foot")).focus);
	await wait(400);
	await page.keyboard.type("echo again > /tmp/typed\n", { delay: 10 });
	await wait(500);
	assert.equal((await guest("cat /tmp/typed")).trim(), "again", "typing after it is back from the dock");
	await page.keyboard.down("Alt"); await page.keyboard.press("Backquote"); await page.keyboard.up("Alt");
	assert((await win("mousepad")).focus, "Alt ` goes to the window before");
	ok("minimize to the dock, back, the switcher");
	await page.evaluate(() => __desk.setIsa("riscv64"));
	const spare = await page.evaluate(() => [...__desk.starts.values()].some((s) => s.key && s.app.id === "calculator" && s.isa === "riscv64"));
	await page.click("#show");
	await wait(300);
	const boxes = await page.evaluate(() => [...document.querySelectorAll(".win")].map((e) => { const r = e.getBoundingClientRect(); return { x: r.x, y: r.y, w: r.width, h: r.height }; }));
	assert(!overlap(boxes[0], boxes[1]), "windows overlap in the overview");
	await page.keyboard.type("calc"); await page.keyboard.press("Enter");
	await until(() => __desk.opened.some((o) => o.app === "calculator"));
	const opened = await page.evaluate(() => __desk.opened.at(-1));
	if (spare) assert(opened.ms < 100, `a program started ahead took ${opened.ms} ms`);
	ok(`overview, search, open: the calculator in ${opened.ms} ms${spare ? ", started ahead" : ""}`);

	// (its keys: 6 * 7 and Enter, which must not go to the dock)
	await page.evaluate(() => __desk.wm.wins.findLast((w) => w.app === "galculator").hooks.close());
	await until(() => !__desk.wm.wins.some((w) => w.app === "galculator"));
	await until(() => [...__desk.starts.values()].some((s) => s.key && s.app.id === "calculator" && s.isa === "riscv64"), null, 30000);
	await page.click('.app[data-app="calculator"]');
	await until(() => __desk.wm.wins.some((w) => w.app === "galculator"));
	await wait(400);
	const picture = () => page.evaluate(() => __desk.wm.wins.find((w) => w.app === "galculator").body.querySelector("canvas").toDataURL());
	const zero = await picture();
	for (const k of ["6", "*", "7", "Enter"]) { await page.keyboard.press(k, { delay: 30 }); await wait(150); }
	await wait(800);
	assert(!(await win("galculator")).min, "Enter went to the dock"); assert.notEqual(await picture(), zero, "the keys did not reach the calculator");
	ok("a program opened from the dock has the keyboard");

	// ---- the clipboard, between programs of two instruction sets
	const env = "XDG_RUNTIME_DIR=/run/user/1000 WAYLAND_DISPLAY=wayland-0";
	await activate((await win("foot")).id);
	await page.keyboard.type("printf 'from-%s' $(uname -m) | wl-copy\n", { delay: 10 });
	await wait(1500);
	assert.equal((await guest(`${env} on x86_64 wl-paste -n`)).trim(), "from-riscv64");
	ok("copied as RISC-V, pasted as x86-64");

	// ---- a menu at the bottom of the screen stays on it
	await page.evaluate(() => { const { wm } = __desk, w = wm.wins.find((w) => w.app === "mousepad"); wm.setTile(w, null, false); w.g.x = 700; w.g.y = 640; wm.layout(); wm.activate(w); });
	await wait(300);
	now = await win("mousepad");
	await page.mouse.click(now.x + 32, now.y + 50);
	const menu = await (await until(() => { const w = __desk.wm.wins.find((w) => w.app === "mousepad"), c = [...w.el.querySelectorAll("canvas")].map((c) => c.getBoundingClientRect()).filter((r) => r.width > 80 && r.width < 420 && r.height > 150); return c.length ? { top: c[0].top, bottom: c[0].bottom } : null; }, null, 5000)).jsonValue();
	assert(menu.top >= 0 && menu.bottom <= 900 - 60, `the menu is at ${JSON.stringify(menu)}`);
	await page.keyboard.press("Escape");
	ok("a menu stays on the screen");

	// ---- every program as every instruction set, then a column for each
	for (const app of APPS) {
		await page.evaluate(([app, isas]) => Promise.race([Promise.all(isas.map((i) => __desk.start(app, i))), new Promise((_, no) => setTimeout(() => no(new Error(`${app} did not open`)), 45000))]).then(() => {}), [app, ISAS]);
		const isas = await page.evaluate(([app, n]) => __desk.opened.filter((o) => o.app === app).slice(-n).map((o) => `${o.isa} ${o.ms}`), [app, 3]);
		ok(`${app}: ${isas.join(", ")} ms`);
	}
	await page.keyboard.press("Control+Alt+KeyG");
	await wait(1500);
	const cols = (await wins()).filter((w) => !w.min), centre = Object.fromEntries(ISAS.map((i) => [i, new Set(cols.filter((w) => w.isa === i).map((w) => w.x))]));
	assert(cols.length >= 18); for (const i of ISAS) assert.equal(centre[i].size, 1, `${i} is not one column`);
	const floor = await page.evaluate(() => __desk.wm.area.h);
	for (const w of cols) assert(w.y >= 0 && w.y + 36 <= floor, `${w.app} (${w.isa}) is under the dock`);
	ok(`${cols.length} windows in a column for each instruction set`);

	// ---- closing ends the program
	await page.evaluate(() => { for (const w of [...__desk.wm.wins]) if (w.app !== "foot") w.hooks.close(); });
	await until(() => __desk.wm.wins.every((w) => w.app === "foot"), null, 15000);
	await page.evaluate(() => { for (const w of [...__desk.wm.wins].slice(1)) w.hooks.close(); });
	await until(() => __desk.wm.wins.length === 1, null, 15000);
	ok("closed windows are gone");

	// ---- full screen takes the dock away, and the window's end brings it back
	await page.evaluate(() => { const [, c, s] = /^c(\d+)s(\d+)$/.exec(__desk.wm.wins[0].id); __desk.desk.wl.engine.setFullscreen(Number(c), Number(s), true); });
	await until(() => __desk.wm.wins[0].full && getComputedStyle(document.getElementById("dock")).display === "none", null, 8000);
	await page.evaluate(() => __desk.wm.wins[0].hooks.close());
	await until(() => !__desk.wm.wins.length, null, 8000);
	assert.notEqual(await page.evaluate(() => getComputedStyle(document.getElementById("dock")).display), "none", "the dock is gone");
	// a program's second window outlives its first and is in the dock then (the page takes the second for a dialog)
	const pair = await page.evaluate(() => { const { wm } = __desk, hooks = { resized() {}, tiled() {}, focused() {}, blurred() {}, visible() {}, moved() {}, close() {} }, add = (id, parent) => wm.add({ id, app: "mousepad", title: id, body: { w: 300, h: 200 }, content: document.createElement("div"), hooks, parent }), a = add("a", null), b = add("b", a); wm.remove(a); wm.activate(a); const r = [b.parent, wm.wins.includes(b), document.querySelectorAll('.app[data-app="editor"] .dots i').length]; wm.remove(b); return r; });
	assert.deepEqual(pair, [null, true, 1]);
	ok("full screen and back, a second window alone");

	// ---- Doom, if it is in the image: emulated, and as pisco translated it
	if (await page.evaluate(() => !!document.querySelector('[data-app="doom"]'))) {
		// closed before it has a window: it and what it started end
		for (const ms of [0, 400]) {
			await page.evaluate((ms) => { void __desk.start("doom", "x86_64", true); return new Promise((r) => setTimeout(() => { __desk.wm.wins.find((w) => w.app === "doom").hooks.close(); r(); }, ms)); }, ms);
			await wait(3500);
			assert(!(await win("doom")), "a start that was closed opens a window");
			assert.equal((await guest("ls -l /proc/[0-9]*/exe 2>/dev/null | grep -c 'doom\\|kwwasi'", "root")).trim(), "0", "a start that was closed goes on");
		}
		ok("a start closed before its window");
		await page.evaluate(() => Promise.all([__desk.start("doom", "aarch64"), __desk.start("doom", "x86_64", true)]).then(() => {}));
		const commits = () => page.evaluate(() => __desk.desks[1].stats.commits);
		const [n, t0] = [await commits(), performance.now()];
		await wait(4000);
		const fps = (await commits() - n) / (performance.now() - t0) * 1000;
		assert(fps > 10, `two Dooms draw ${fps.toFixed(1)} frames a second`);
		assert.equal((await guest("ls -l /proc/[0-9]*/exe 2>/dev/null | grep -c doom", "root")).trim(), "2");
		await page.evaluate(() => { for (const w of [...__desk.wm.wins]) if (w.app === "doom") w.hooks.close(); });
		await until(() => !__desk.wm.wins.some((w) => w.app === "doom"), null, 15000);
		await wait(500);
		assert.equal((await guest("ls -l /proc/[0-9]*/exe 2>/dev/null | grep -c 'doom\\|kwwasi'", "root")).trim(), "0");
		ok(`two Dooms, ${fps.toFixed(0)} frames a second together, and none after they are closed`);
	}

	// ---- a small screen
	await page.setViewportSize({ width: 720, height: 520 });
	await wait(300);
	for (const w of await wins()) assert(w.x < 720 - 40 && w.y < 520 - 72, "a window is out of reach");
	const dock = await page.evaluate(() => { const r = document.getElementById("dock").getBoundingClientRect(); return [r.left, r.right]; });
	assert(dock[0] >= 0 && dock[1] <= 720, `the dock is at ${dock}`);
	ok("a small screen");
}
