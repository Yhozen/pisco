// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Gabriel Perez <gabriel@garox.org>
// The multi-ISA demo page: restore a booted unkernel guest from a snapshot
// (or boot it cold with ?cold=1), time each step, and drive the shell.
// ?auto=demo|bench runs that script once the shell answers.
import { createKernel, decodeSnapshot, decodeSnapshotStream, MemoryFs, serveWasiPrograms, type KernelHandle } from "unkernel-web";
import { Terminal } from "@xterm/xterm";
import { FitAddon } from "@xterm/addon-fit";

const t0 = performance.now(); // ms since navigation start
const params = new URLSearchParams(location.search);
// ?jit=0: kwemu interprets only (for comparing the JIT and pisco's AOT build).
const JIT = params.get("jit") !== "0";
const timings: Record<string, number | string> = { "script start (since navigation)": t0 };
(window as any).__timings = timings;
const MEM = 256;
const CMDLINE = "console=hvc0 rdinit=/init";
// /dev/fb0: six 320x200 slots side by side (doom3), and a row under them for each copy's frame counter.
const DISPLAY = { width: 1920, height: 208 };
const SLOTS = ["x86_64", "aarch64", "riscv64", "x86_64-aot", "aarch64-aot", "riscv64-aot"];
const ISAS = ["x86_64", "aarch64", "riscv64"] as const;
const ENGINE: Record<string, string> = { x86_64: "kwemu x86-64 + JIT", i386: "kwemu x86, 32-bit mode + JIT", aarch64: "kwemu A64 + JIT", riscv64: "kwemu RV64 + JIT", "x86_64-aot": "pisco AOT wasm, via kwwasi", "riscv64-aot": "pisco AOT wasm (RV64 front end), via kwwasi", "aarch64-aot": "pisco AOT wasm (AArch64 front end), via kwwasi" };

const term = new Terminal({ fontSize: 14, fontFamily: "'DejaVu Sans Mono', ui-monospace, monospace", lineHeight: 1.2, theme: { background: "#000000" }, convertEol: false, scrollback: 5000 });
const fit = new FitAddon();
term.loadAddon(fit);
term.open(document.getElementById("term")!);
fit.fit();

const tbody = document.querySelector("#timings tbody")!;
function row(label: string, value: string, big = false) {
	const tr = document.createElement("tr");
	if (big) tr.className = "big";
	tr.innerHTML = `<td>${label}</td><td class="v">${value}</td>`;
	tbody.appendChild(tr);
}
const ms = (v: number) => `${v.toFixed(1)} ms`;
function mark(label: string, v: number, big = false) { timings[label] = v; row(label, ms(v), big); }

let vm: KernelHandle | undefined;
let text = "";
let waiters: { re: RegExp; resolve: (t: number) => void }[] = [];
function feed(b: Uint8Array) {
	term.write(b);
	text += new TextDecoder().decode(b);
	if (text.length > 200000) text = text.slice(-100000);
	waiters = waiters.filter((w) => { if (w.re.test(text)) { w.resolve(performance.now()); return false; } return true; });
}
function waitFor(re: RegExp): Promise<number> {
	return new Promise((resolve) => { if (re.test(text)) resolve(performance.now()); else waiters.push({ re, resolve }); });
}
const PROMPT = /~ # (\x1b\[6n)?$/;
term.onData((d) => vm?.write(d));

async function attach(k: KernelHandle) {
	vm = k;
	// The guest's wasm programs (the pisco-lifted x86-64 CoreMark): binfmt_misc hands them to kwwasi, which
	// runs them here, each in a worker of this page, on the browser's own wasm engine.
	serveWasiPrograms(k.vsock!, { log: (m: string) => console.log(m) });
	k.onOutput(feed);
	k.resize(term.cols, term.rows);
	window.addEventListener("resize", () => { fit.fit(); k.resize(term.cols, term.rows); });
}

let kernelModule: WebAssembly.Module | undefined;
async function fetchKernel() {
	const a = performance.now();
	const mod = kernelModule = await WebAssembly.compileStreaming(fetch("kernel.wasm"));
	mark("kernel.wasm fetch + compile", performance.now() - a);
	return mod;
}

async function restore() {
	if (params.get("stream") !== "0" && params.get("snap") !== "gz") return restoreStreaming();
	const [mod, snapBytes] = await Promise.all([fetchKernel(), (async () => {
		// ?snap=gz fetches the gzipped copy (19 MiB -> about 4; for a slow link):
		// on localhost the plain one is faster (the gunzip competes with the compile).
		const a = performance.now();
		const gz = params.get("snap") === "gz";
		const r = await fetch(gz ? "multiisa.snap.gz" : "multiisa.snap");
		const wire = Number(r.headers.get("content-length") ?? 0);
		const b = new Uint8Array(await new Response(gz ? r.body!.pipeThrough(new DecompressionStream("gzip")) : r.body).arrayBuffer());
		mark(`snapshot fetch${gz ? " + gunzip" : ""} (${(wire / 1048576).toFixed(1)} → ${(b.byteLength / 1048576).toFixed(1)} MiB)`, performance.now() - a);
		return b;
	})()]);
	const rs = performance.now();
	const snap = decodeSnapshot(snapBytes, { forRestore: true }); // chunks copied once, straight into the new machine
	const rd = performance.now();
	mark("decode snapshot", rd - rs);
	// each boot stage's time since createKernel was called, in the timings JSON only
	const onProgress = (p: { stage: string }) => { timings[`createKernel stage: ${p.stage} (ms after the call)`] = performance.now() - rd; };
	const k = await createKernel({ kernel: mod, restore: snap, memoryMiB: MEM, vsock: true, display: DISPLAY, jit: JIT, onProgress });
	mark("createKernel (restore)", performance.now() - rd);
	const ta = performance.now();
	await attach(k);
	text = "";
	k.write("\r");
	const tw = performance.now();
	const tp = await waitFor(PROMPT);
	timings["attach (terminal, kwwasi) (ms)"] = tw - ta;
	timings["Enter → prompt (ms)"] = tp - tw;
	mark("restore start → shell prompt", tp - rs, true);
	mark("page load → shell prompt", tp, true);
	restored = { mod, snapBytes };
	const again = Number(params.get("again") ?? 0);
	if (again > 0) warmRuns = await warmRestores(mod, snapBytes, again);
}
// The default (?stream=0: the old way, download, then decode and restore): the machine is made while the snapshot downloads. The snapshot's header comes first (decodeSnapshotStream),
// createKernel allocates and instantiates the kernel as soon as the module is compiled, and each memory chunk goes into
// the machine's memory as it arrives; when the last byte is in, little is left but to start it. "restore start" is
// then the end of the download (what is left after the bytes are in); "page load → shell prompt" compares either way.
async function restoreStreaming() {
	const kp = fetchKernel();
	const a = performance.now();
	const r = await fetch("multiisa.snap");
	const wire = Number(r.headers.get("content-length") ?? 0);
	const dl = await decodeSnapshotStream(r.body!, wire, { byob: params.get("byob") !== "0" });
	timings["snapshot header in (ms after its fetch)"] = performance.now() - a;
	const mod = await kp;
	const rd = performance.now();
	const onProgress = (p: { stage: string }) => { timings[`createKernel stage: ${p.stage} (ms after the call)`] = performance.now() - rd; };
	const made = createKernel({ kernel: mod, restore: dl.snapshot, memoryMiB: MEM, vsock: true, display: DISPLAY, jit: JIT, onProgress });
	const snapBytes = await dl.bytes;
	const rs = performance.now();
	mark(`snapshot fetch, streamed into the machine (${(wire / 1048576).toFixed(1)} MiB)`, rs - a);
	const k = await made;
	mark("createKernel (restore)", performance.now() - rd);
	timings["createKernel: left after the download (ms)"] = performance.now() - rs;
	const ta = performance.now();
	await attach(k);
	text = "";
	k.write("\r");
	const tw = performance.now();
	const tp = await waitFor(PROMPT);
	timings["attach (terminal, kwwasi) (ms)"] = tw - ta;
	timings["Enter → prompt (ms)"] = tp - tw;
	mark("restore start → shell prompt", tp - rs, true);
	mark("page load → shell prompt", tp, true);
	restored = { mod, snapBytes };
	const again = Number(params.get("again") ?? 0);
	if (again > 0) warmRuns = await warmRestores(mod, snapBytes, again);
}
let restored: { mod: WebAssembly.Module; snapBytes: Uint8Array } | undefined;
let warmRuns: number[] = [];

// ?again=N: N more restores of the same snapshot in this tab, each to its shell prompt, then stopped
// (the kernel module already compiled, its functions already compiled by V8 on first use): what a restore
// costs once the page is warm, beside the first restore above, which compiles as it goes.
async function warmRestores(mod: WebAssembly.Module, snapBytes: Uint8Array, n: number) {
	const runs: number[] = [];
	for (let i = 0; i < n; i++) {
		await sleep(300);
		const rs = performance.now();
		const k = await createKernel({ kernel: mod, restore: decodeSnapshot(snapBytes, { forRestore: true }), memoryMiB: MEM, vsock: true, display: DISPLAY, jit: JIT });
		let out = "";
		const prompt = new Promise<number>((resolve) => k.onOutput((b) => { out += new TextDecoder().decode(b); if (PROMPT.test(out)) resolve(performance.now()); }));
		k.write("\r");
		const tp = await prompt;
		runs.push(tp - rs);
		timings[`warm restore ${i + 1}: restore start → shell prompt (ms)`] = tp - rs;
		await k.stop();
	}
	const sorted = [...runs].sort((a, b) => a - b);
	mark(`restore again, warm tab (median of ${n})`, sorted[n >> 1], true);
	timings[`warm restore min (ms)`] = sorted[0];
	return runs;
}
async function again() {
	if (busy || !vm || !restored) return;
	lock(true);
	const runs = await warmRestores(restored.mod, restored.snapBytes, 5);
	await narrate(`5 more machines restored from the same snapshot in this tab, each to its shell prompt: ${runs.map((r) => r.toFixed(0)).join(" / ")} ms`);
	lock(false);
}

async function cold() {
	document.getElementById("mode")!.textContent = "cold boot";
	const [mod, initrd] = await Promise.all([fetchKernel(), (async () => {
		const a = performance.now();
		const b = new Uint8Array(await (await fetch("initrd.cpio")).arrayBuffer());
		mark(`initramfs fetch (${(b.byteLength / 1048576).toFixed(1)} MiB)`, performance.now() - a);
		return b;
	})()]);
	const bs = performance.now();
	const k = await createKernel({ kernel: mod, initrd, cmdline: CMDLINE, memoryMiB: MEM, vsock: true, display: DISPLAY, jit: JIT });
	await attach(k);
	const tp = await waitFor(PROMPT);
	mark("boot start → shell prompt (cold)", tp - bs, true);
	mark("page load → shell prompt", tp, true);
}

const sleep = (n: number) => new Promise((r) => setTimeout(r, n));
async function type(cmd: string, slow = true) {
	text = "";
	for (const ch of cmd) { vm!.write(ch); if (slow) await sleep(18); }
	await sleep(slow ? 250 : 0);
	vm!.write("\r");
	await sleep(50);
	await waitFor(PROMPT);
	if (slow) await sleep(900); // time to read it (and for the recording)
	return text;
}

/** A narration line shown in the terminal by the page (not typed into the shell): replaces the
 * waiting prompt line, then an empty command brings a fresh prompt back under it. */
async function narrate(line: string) {
	term.write(`\r\x1b[2K\x1b[1;36m▸ ${line}\x1b[0m`); // the shell's newline ends it
	await type("", true);
}

const benchBody = document.querySelector("#benchtab tbody")!;
let nativeIps = 0;
function benchRows(out: string) {
	for (const m of out.matchAll(/BENCH (\S+)\s+([\d.]+) it\/s\s+(\d+) it\s+([\d.]+) s\s+(.*)/g)) {
		const [, isa, ips, it, secs, crc] = m;
		const tr = document.createElement("tr");
		const frac = nativeIps ? Number(ips) / nativeIps : 0;
		const rel = nativeIps ? `${(100 * frac).toFixed(1)} %<div class="bar ${isa.replace("-aot", "")}" style="width:${Math.min(100, 100 * frac).toFixed(1)}%"></div>` : "";
		tr.innerHTML = `<td class="${isa.replace("-aot", "")}">${isa}</td><td>${JIT || isa.endsWith("-aot") ? ENGINE[isa] ?? "" : (ENGINE[isa] ?? "").replace(" + JIT", ", interpreter only")}</td><td>${Number(ips).toFixed(0)}</td><td class="rel">${rel}</td>`;
		tr.title = `${it} iterations in ${secs} s, ${crc}`;
		benchBody.appendChild(tr);
		timings[`coremark ${isa} it/s (${it} it, ${secs} s, ${crc.trim()})`] = Number(ips);
	}
}

let busy = false;
function lock(on: boolean) { busy = on; for (const b of document.querySelectorAll("button")) (b as HTMLButtonElement).disabled = on; }

// ClairLabs' video times sum(1..200000) in each ISA (rv64 1.0 ms, aarch64 27.1, x86_64 615.7): the same
// loop here (isa sum), twice per ISA: the first run includes kwemu's JIT compiling it, the second finds it
// in the JIT's cache.
const SUM = "for a in riscv64 aarch64 i386 x86_64; do isa-$a sum; isa-$a sum; done";
// The same command, coremark-<isa>, with the guest kernel's kwaot binfmt on (the translation) and off (kwemu).
const kwaot = (n: number) => "for e in 1 0; do echo $e > /sys/module/kwaot/parameters/enable; for a in x86_64 aarch64 riscv64; do printf 'kwaot.enable=%s coremark-%-8s ' $e $a; coremark-$a 0x0 0x0 0x66 " + n + " | sed -n 's/^Iterations.Sec *: \\([0-9]*\\).*/\\1 it\\/s/p'; done; done; echo 1 > /sys/module/kwaot/parameters/enable";
function sumTimings(out: string, how: string) {
	const seen: Record<string, number> = {};
	for (const m of out.matchAll(/^(\S+)\s+\(uname -m \S+\) sum\(1\.\.(\d+)\) = \d+ in ([\d.]+) ms/gm)) {
		seen[m[1]] = (seen[m[1]] ?? 0) + 1;
		timings[`sum(1..${m[2]}) ${m[1]} run ${seen[m[1]]} ${how} (ms)`] = Number(m[3]);
	}
}
async function demo() {
	if (busy || !vm) return;
	lock(true);
	await narrate("the shell is an aarch64 busybox; next to it, one small C program built for four ISAs (i386: static ELF32, on kwemu's x86 front end in 32-bit mode)");
	await type("uname -m; cd /opt/multiisa; file */isa x86_64/coremark.aot.wasm riscv64/coremark.aot.wasm aarch64/coremark.aot.wasm; cd");
	await type("for a in x86_64 i386 aarch64 riscv64; do isa-$a; done");
	await type("for a in x86_64 i386 aarch64 riscv64; do isa-$a cpuinfo; done");
	await narrate("one pipeline, four ISAs, one kernel: each stage tags its input with its own ISA");
	await type("seq 3 | isa-x86_64 filter | isa-i386 filter | isa-aarch64 filter | isa-riscv64 filter");
	await type("isa-riscv64 > /tmp/note; isa-x86_64 filter < /tmp/note | isa-aarch64 filter");
	await narrate("the loop from ClairLabs' video, sum(1..200000), twice per ISA (the first run includes the JIT compiling it)");
	sumTimings(await type(SUM), "demo");
	benchBody.innerHTML = "";
	await narrate("a real program too: Alpine's busybox for each ISA, alone and piped across ISAs");
	await type("for a in x86_64 aarch64 riscv64; do bb-$a seq 50000 | bb-$a sha256sum; done");
	await type("bb-x86_64 seq 50000 | bb-riscv64 sha256sum");
	await narrate("the kernel picks the engine at execve: an ELF with a translation in /var/cache/kwaot runs it (wasm, through kwwasi), any other on kwemu's JIT");
	await type("find /var/cache/kwaot -name '*.wasm'");
	await type(kwaot(2000));
	await narrate("CoreMark in each ISA, then the same three builds lifted to wasm by pisco (run through kwwasi)");
	benchRows(await type("bench 1000"));
	timings["demo done"] = performance.now();
	lock(false);
}
async function bench() {
	if (busy || !vm) return;
	lock(true);
	benchBody.innerHTML = "";
	benchRows(await type("bench"));
	timings["bench done"] = performance.now();
	lock(false);
}
// --- Doom on three ISAs at once -------------------------------------------------------------
// The guest's doom3 runs doomgeneric for x86_64, aarch64 and riscv64, ISA n drawing 320x200 at
// x = 320n of /dev/fb0 and counting its frames in row 200 (a u32 at x = 320n). The page paints the
// three slots and turns each counter into that process's own frame rate.
const slots = [...document.querySelectorAll<HTMLCanvasElement>(".slot canvas")].map((c) => c.getContext("2d")!);
const fpsEls = [...document.querySelectorAll<HTMLElement>(".slot .fps")];
for (const [i, c] of slots.entries()) {
	c.fillStyle = "#111"; c.fillRect(0, 0, 320, 200);
	c.fillStyle = "#8b949e"; c.font = "13px system-ui, sans-serif"; c.textAlign = "center";
	c.fillText(`${["x86-64", "AArch64", "RISC-V 64", "x86-64 → wasm (pisco)", "AArch64 → wasm (pisco)", "RISC-V 64 → wasm (pisco)"][i]} build of doomgeneric`, 160, 92);
	c.fillText("press “Doom ×3 ISAs”", 160, 112);
}
let wadMounted: Promise<void> | undefined;
let wadFs: MemoryFs | undefined;
// /wad: Freedoom and (a build with mkinitrd.sh's DOOM_FILES) Doom's six programs, which the guest links
// to there: kept out of the initramfs and the snapshot, fetched when Doom first starts.
function mountWad() {
	return (wadMounted ??= (async () => {
		const a = performance.now();
		const get = async (u: string) => new Uint8Array(await (await fetch(u)).arrayBuffer());
		const list = await fetch("doom/index.txt").then((r) => r.ok ? r.text() : "", () => "");
		const names = list.split("\n").filter((n) => n && n !== "index.txt");
		const [wad, ...progs] = await Promise.all([get("freedoom1.wad"), ...names.map((n) => get(`doom/${n}`))]);
		const fs = new MemoryFs();
		fs.writeFile("freedoom1.wad", wad);
		names.forEach((n, i) => fs.writeFile(n, progs[i], { mode: 0o755 }));
		await vm!.mount("/wad", fs, { readOnly: true });
		wadFs = fs;
		const mib = (wad.byteLength + progs.reduce((s, p) => s + p.byteLength, 0)) / 1048576;
		timings[`/wad fetch + mount (Freedoom${names.length ? ` + ${names.length} Doom programs` : ""}, ${mib.toFixed(1)} MiB)`] = performance.now() - a;
	})());
}
let painting = false;
const counters = SLOTS.map(() => 0), lastCount = SLOTS.map(() => -1);
let lastT = 0;
function paint() {
	if (!painting) return;
	requestAnimationFrame(paint);
	const f = vm?.frame();
	if (!f || f.width < 320 * SLOTS.length || f.height < 201) return;
	for (let i = 0; i < SLOTS.length; i++) {
		const img = new ImageData(320, 200);
		for (let y = 0; y < 200; y++) img.data.set(f.data.subarray((y * f.width + i * 320) * 4, (y * f.width + i * 320 + 320) * 4), y * 1280); // 320 px * 4 bytes
		slots[i].putImageData(img, 0, 0);
		const o = (200 * f.width + i * 320) * 4; // readRGBA: R = bits 16-23, G = 8-15, B = 0-7 (bits 24-31 are lost)
		counters[i] = (f.data[o] << 16) | (f.data[o + 1] << 8) | f.data[o + 2];
	}
	const now = performance.now();
	if (now - lastT >= 1000) {
		for (let i = 0; i < SLOTS.length; i++) {
			if (lastCount[i] >= 0 && counters[i] >= lastCount[i]) {
				const fps = ((counters[i] - lastCount[i]) * 1000) / (now - lastT);
				fpsEls[i].textContent = counters[i] ? `${fps.toFixed(0)} fps` : "–";
				(timings as any)[`doom fps ${SLOTS[i]}`] = Number(fps.toFixed(1));
			}
			lastCount[i] = counters[i];
		}
		lastT = now;
	}
}
function startPaint() {
	lastCount.fill(-1); lastT = 0;
	if (!painting) { painting = true; requestAnimationFrame(paint); }
}
const doomBody = document.querySelector("#doomtab tbody")!;
function doomRows(out: string, how: string) {
	for (const m of out.matchAll(/(x86_64-aot|aarch64-aot|riscv64-aot|x86_64|aarch64|riscv64): timed (\d+) gametics in (\d+) realtics \(([\d.]+) fps\)/g)) {
		const tr = document.createElement("tr");
		tr.innerHTML = `<td class="${m[1].endsWith("-aot") ? "aot" : m[1]}">${m[1]} ${how}</td><td>${Number(m[4]).toFixed(1)}</td>`;
		doomBody.appendChild(tr);
		timings[`doom timedemo ${m[1]} ${how} fps`] = Number(m[4]);
	}
}
let doomRunning = false;
async function doom(seconds = 0) {
	if (busy || !vm) return;
	lock(true);
	await mountWad();
	if (doomRunning) { await type("kill %1; wait", true); doomRunning = false; }
	startPaint();
	await narrate("Doom from one C source: x86-64, AArch64, RISC-V 64 emulated, then each translated to wasm ahead of time (all three by pisco); one kernel");
	await type("doom3 &");
	doomRunning = true;
	if (seconds) { await sleep(seconds * 1000); await type("kill %1; wait"); doomRunning = false; }
	lock(false);
}
async function race() {
	if (busy || !vm) return;
	lock(true);
	await mountWad();
	if (doomRunning) { await type("kill %1; wait", true); doomRunning = false; }
	startPaint();
	await narrate("the same 7117-tic demo, flat out, all six at once (the emulated three share one guest CPU)");
	doomRows(await type("doom3 -- -timedemo demo1"), "(6 at once)");
	timings["race done"] = performance.now();
	lock(false);
}
// --- Fork: snapshot the running machine (Doom and all) and resume copies of it beside it --------------
// The copies get the same WAD mounted again (a mount survives a restore with its open files). The pisco copy
// of Doom does not come along: its program runs in a worker of the original's connection, so in a copy its
// kwwasi finds no host and that slot stops; the three emulated ones go on in every copy.
const clones: { k: KernelHandle; i: number; ctx: CanvasRenderingContext2D; fps: HTMLElement; last: number[]; lastT: number }[] = [];
function paintClones() {
	if (!clones.length) return;
	requestAnimationFrame(paintClones);
	const now = performance.now();
	for (const c of clones) {
		const f = c.k.frame();
		if (!f || f.width < DISPLAY.width || f.height < 201) continue;
		c.ctx.putImageData(new ImageData(f.data.slice(0, DISPLAY.width * 200 * 4), DISPLAY.width, 200), 0, 0);
		if (now - c.lastT >= 1000) {
			// every slot's frame counter (row 200), as in the original's panel
			const n = SLOTS.map((_, s) => { const o = (200 * f.width + s * 320) * 4; return (f.data[o] << 16) | (f.data[o + 1] << 8) | f.data[o + 2]; });
			if (c.lastT) {
				const fps = n.map((v, s) => ((v - c.last[s]) * 1000) / (now - c.lastT));
				c.fps.textContent = `x86-64/A64/RV64: JIT ${fps.slice(0, 3).map((v) => v.toFixed(0)).join("/")} · AOT ${fps.slice(3).map((v) => v.toFixed(0)).join("/")} fps`;
				fps.forEach((v, s) => { (timings as any)[`fork: copy ${c.i} doom fps ${SLOTS[s]}`] = Number(v.toFixed(1)); });
			}
			c.last = n; c.lastT = now;
		}
	}
}
const AOT_AGAIN = `for p in /proc/[0-9]*; do case "$(tr '\\0' ' ' < $p/cmdline 2>/dev/null)" in *doom.ao[t].wasm*|*doom.rv2[c].wasm*|*doom.a2[c].wasm*) kill -9 \${p#/proc/};; esac; done
for f in /tmp/doom-slot*-*; do [ -p "$f" ] || continue; n=\${f#/tmp/doom-slot}; a=\${n#*-}; n=\${n%%-*}
setsid doom-$a -kwout - -kwslot $n -kwmapwad -iwad /wad/freedoom1.wad </dev/null >$f 2>/dev/null & done; echo restarted`;
async function fork(n = 2) {
	if (busy || !vm || !kernelModule) return;
	lock(true);
	await narrate(`fork: snapshot this running machine and resume ${n} copies of it, here, beside it`);
	const a = performance.now();
	let snap: any;
	// commit: the host file systems (the WAD) come along; hold "continue": the original goes on afterwards
	await vm.snapshot({ commit: (s) => { snap = s; }, hold: () => "continue", dropCaches: false });
	const b = performance.now();
	timings["fork: snapshot of the running machine (ms)"] = b - a;
	const box = document.getElementById("clones")!;
	box.hidden = false;
	// (a second fork adds copies after the first's: numbered on from them)
	const first = clones.length, resumes: number[] = [];
	for (let i = first; i < first + n; i++) {
		const c0 = performance.now();
		// each copy in a worker of its own (the original runs inline, on this thread)
		const k = await createKernel({ worker: true, kernel: kernelModule, restore: snap, memoryMiB: MEM, vsock: true, display: DISPLAY, jit: JIT,
			...(wadFs ? { mounts: { "/wad": { fs: wadFs, readOnly: true } } } : {}) });
		serveWasiPrograms(k.vsock!, { log: (m: string) => console.log(`[clone ${i + 1}] ${m}`) });
		const ms = performance.now() - c0;
		// The pisco copy of Doom ran in a worker of the original's: in this copy it is cut off. Stop
		// it and start it again here, into the same FIFO, where the copy's native relay is waiting.
		void k.exec("sh", ["-c", AOT_AGAIN], { timeout: 60000 })
			.then((r) => console.log(`[clone ${i + 1}] aot again: ${r.exitCode} ${r.stdout}${r.stderr}`))
			.catch((e) => console.log(`[clone ${i + 1}] aot again: ${e}`));
		timings[`fork: copy ${i + 1} createKernel (restore) (ms)`] = ms;
		resumes.push(ms);
		const div = document.createElement("div");
		div.className = "clone";
		div.innerHTML = `<canvas width="${DISPLAY.width}" height="200"></canvas><div class="lab">copy ${i + 1} · snapshot ${(b - a).toFixed(0)} ms + resume ${ms.toFixed(0)} ms <b class="fps"></b></div>`;
		box.appendChild(div);
		clones.push({ k, i: i + 1, ctx: div.querySelector("canvas")!.getContext("2d")!, fps: div.querySelector(".fps")!, last: SLOTS.map(() => 0), lastT: 0 });
		if (clones.length === 1) requestAnimationFrame(paintClones);
	}
	term.write(`\r\x1b[2K\x1b[1;35m▸ ${n} copies running: snapshot ${(b - a).toFixed(0)} ms, resume ${resumes.map((ms) => ms.toFixed(0)).join(" / ")} ms\x1b[0m`);
	await type("", true);
	lock(false);
}
document.getElementById("fork")!.onclick = () => fork();
document.getElementById("doom")!.onclick = () => doom();
document.getElementById("race")!.onclick = race;
document.getElementById("demo")!.onclick = demo;
document.getElementById("bench")!.onclick = bench;
document.getElementById("again")!.onclick = again;
document.getElementById("cold")!.onclick = () => { location.search = "?cold=1"; };

async function refs() {
	try {
		const r = await (await fetch("results.json")).json();
		nativeIps = r.native_x86_64 ?? 0;
		const tb = document.querySelector("#ref tbody")!;
		for (const e of r.rows) {
			const tr = document.createElement("tr");
			const frac = nativeIps ? e.ips / nativeIps : 0;
			const cls = /^riscv64/.test(e.label) ? "riscv64" : /^aarch64/.test(e.label) ? "aarch64" : "x86_64";
			tr.innerHTML = `<td title="${e.how}">${e.label}</td><td>${Number(e.ips).toFixed(0)}</td><td class="rel">${nativeIps ? `${(100 * frac).toFixed(1)} %<div class="bar ${cls}" style="width:${Math.min(100, 100 * frac).toFixed(1)}%"></div>` : ""}</td>`;
			tb.appendChild(tr);
		}
		document.getElementById("refnote")!.textContent = r.note ?? "";
		document.getElementById("vswasm")!.textContent = r.pisco_vs_wasm ?? "";
		const db = document.querySelector("#doomref tbody")!;
		for (const e of r.doom?.rows ?? []) {
			const tr = document.createElement("tr");
			const cls = /aot/.test(e.label) ? "aot" : /^riscv64/.test(e.label) ? "riscv64" : /^aarch64/.test(e.label) ? "aarch64" : "x86_64";
			tr.innerHTML = `<td class="${cls}" title="${e.how}">${e.label}</td><td>${e.fps}</td>`;
			db.appendChild(tr);
		}
		document.getElementById("doomnote")!.textContent = r.doom?.note ?? "";
	} catch {}
}

lock(true);
const refsDone = refs(); // not on the startup path
try {
	if (params.get("cold")) await cold(); else await restore();
	timings.ready = "yes";
} catch (e) {
	term.write(`\r\n\x1b[31m${(e as Error).stack ?? e}\x1b[0m\r\n`);
	timings.error = String(e);
}
await refsDone;
lock(false);
term.focus();
const auto = params.get("auto");
if (auto === "demo") await demo();
if (auto === "bench") await bench();
if (auto === "doom") await doom(Number(params.get("secs") ?? 0));
if (auto === "race") await race();
// ?auto=film: the short recording (demo.mp4): a taste of the shell, Doom x6, then the fork.
async function film() {
	lock(true);
	const t = timings["restore start → shell prompt"] as number | undefined;
	await type("", false); // the shell redraws its line for the terminal's size first
	await narrate(t ? `restored from a snapshot: shell prompt ${t.toFixed(0)} ms after the restore started${warmRuns.length ? `; ${warmRuns.length} more restores in this tab: ${warmRuns.map((r) => r.toFixed(0)).join(" / ")} ms` : ""}` : "booted");
	await type("seq 3 | isa-x86_64 filter | isa-i386 filter | isa-aarch64 filter | isa-riscv64 filter");
	sumTimings(await type(SUM), "film");
	await narrate("the same name, coremark-<isa>: the kernel runs its wasm translation when it has one, kwemu otherwise");
	await type(kwaot(1000));
	lock(false);
	await doom();
	await sleep(5000);
	await fork();
	await sleep(5000);
	// the race in the original (the copies play on): the three wasm builds finish first, in ~9 s; the film
	// ends while the emulated three are still running
	void race();
	await sleep(14000);
}
if (auto === "film") await film();
if (auto === "fork") { await doom(); await sleep(4000); await fork(); await sleep(Number(params.get("after") ?? 8) * 1000); }
if (auto) timings.autoDone = "yes";
