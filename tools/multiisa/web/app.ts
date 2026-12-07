// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Gabriel Perez <gabriel@garox.org>
// The multi-ISA demo page: restore a booted unkernel guest from a snapshot
// (or boot it cold with ?cold=1), time each step, and drive the shell.
// ?auto=demo|bench runs that script once the shell answers.
import { createKernel, decodeSnapshot, serveWasiPrograms, type KernelHandle } from "unkernel-web";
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
const ISAS = ["x86_64", "aarch64", "riscv64"] as const;
const ENGINE: Record<string, string> = { x86_64: "kwemu x86-64 + JIT", aarch64: "kwemu A64 + JIT", riscv64: "kwemu RV64 + JIT", "x86_64-aot": "pisco AOT wasm, via kwwasi" };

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

async function fetchKernel() {
	const a = performance.now();
	const mod = await WebAssembly.compileStreaming(fetch("kernel.wasm"));
	mark("kernel.wasm fetch + compile", performance.now() - a);
	return mod;
}

async function restore() {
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
	const snap = decodeSnapshot(snapBytes);
	const rd = performance.now();
	mark("decode snapshot", rd - rs);
	const k = await createKernel({ kernel: mod, restore: snap, memoryMiB: MEM, vsock: true, jit: JIT });
	mark("createKernel (restore)", performance.now() - rd);
	await attach(k);
	text = "";
	k.write("\r");
	const tp = await waitFor(PROMPT);
	mark("restore start → shell prompt", tp - rs, true);
	mark("page load → shell prompt", tp, true);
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
	const k = await createKernel({ kernel: mod, initrd, cmdline: CMDLINE, memoryMiB: MEM, vsock: true, jit: JIT });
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

async function demo() {
	if (busy || !vm) return;
	lock(true);
	await narrate("the shell is an aarch64 busybox; next to it, one small C program built for three ISAs");
	await type("uname -m; cd /opt/multiisa; file */isa x86_64/coremark.aot.wasm; cd");
	await type("for a in x86_64 aarch64 riscv64; do isa-$a; done");
	await type("for a in x86_64 aarch64 riscv64; do isa-$a cpuinfo; done");
	await narrate("one pipeline, three ISAs, one kernel: each stage tags its input with its own ISA");
	await type("seq 3 | isa-x86_64 filter | isa-aarch64 filter | isa-riscv64 filter");
	await type("isa-riscv64 > /tmp/note; isa-x86_64 filter < /tmp/note | isa-aarch64 filter");
	benchBody.innerHTML = "";
	await narrate("a real program too: Alpine's busybox for each ISA, alone and piped across ISAs");
	await type("for a in x86_64 aarch64 riscv64; do bb-$a seq 50000 | bb-$a sha256sum; done");
	await type("bb-x86_64 seq 50000 | bb-riscv64 sha256sum");
	await narrate("CoreMark in each ISA, then the pisco-lifted x86-64 build (wasm, run through kwwasi)");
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
document.getElementById("demo")!.onclick = demo;
document.getElementById("bench")!.onclick = bench;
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
if (auto) timings.autoDone = "yes";
