// SPDX-License-Identifier: GPL-2.0-or-later
// Boot the multi-ISA guest cold in Node (unkernel SDK from a source checkout),
// time boot -> shell prompt, save a snapshot, then restore it and time
// restore -> first command answered.
//   node snapshot.mjs <unkernel-checkout> <kernel.wasm> <initrd.cpio> <out.snap> [memMiB]
import { readFileSync, writeFileSync } from "node:fs";
import { performance } from "node:perf_hooks";
import path from "node:path";
import { pathToFileURL } from "node:url";

const [uk, kernelPath, initrdPath, out, mem = "256"] = process.argv.slice(2);
const { createKernel, encodeSnapshot, decodeSnapshot } = await import(pathToFileURL(path.join(uk, "js/node.ts")).href);
const kernel = new WebAssembly.Module(readFileSync(kernelPath));   // compile once, outside the timings
const opts = { kernel, cmdline: "console=hvc0 rdinit=/init", memoryMiB: Number(mem), vsock: true, display: { width: 1600, height: 208 } };   // vsock: kwwasi (pisco-lifted programs); display: doom3's /dev/fb0

function waitFor(vm, re) {
	let buf = "";
	return new Promise((resolve) => vm.onOutput((b) => { buf += new TextDecoder().decode(b); if (re.test(buf)) resolve(performance.now()); }));
}

// Answer the shell's cursor-position queries (ESC [ 6 n) as a terminal does (the page's xterm.js does too):
// busybox's line editor asks after each prompt and, when the next line is entered, waits 20 ms for an answer
// that never came here. Unanswered at snapshot time, that wait was in every restore's first command.
function answerCursorQueries(vm) {
	let line = "";
	vm.onOutput((b) => {
		const t = new TextDecoder().decode(b);
		for (const part of t.split(/(\x1b\[[0-9;?]*[A-Za-z])/)) {
			if (part === "\x1b[6n") vm.write(`\x1b[1;${[...line].length + 1}R`);
			else if (/^\x1b\[[0-9;]*[HJ]$/.test(part)) line = "";
			else if (!part.startsWith("\x1b")) { const k = Math.max(part.lastIndexOf("\n"), part.lastIndexOf("\r")); line = k >= 0 ? part.slice(k + 1) : line + part; }
		}
	});
}

// cold boot
let t0 = performance.now();
const vm = await createKernel({ ...opts, initrd: readFileSync(initrdPath) });
answerCursorQueries(vm);
const prompt = waitFor(vm, /base.*~ # $/);
const tPrompt = await prompt;
console.log(`cold boot: createKernel -> prompt ${(tPrompt - t0).toFixed(1)} ms`);
vm.write("clear\n");
await new Promise((r) => setTimeout(r, 300));
let bytes;
await vm.snapshot({ commit: (snap) => { bytes = encodeSnapshot(snap); writeFileSync(out, bytes); } });
console.log(`snapshot: ${(bytes.byteLength / 1048576).toFixed(2)} MiB -> ${out}`);

// restore
for (let i = 0; i < 3; i++) {
	t0 = performance.now();
	const snap = decodeSnapshot(new Uint8Array(readFileSync(out)), { forRestore: true });
	const t1 = performance.now();
	const vm2 = await createKernel({ ...opts, restore: snap });
	answerCursorQueries(vm2);
	const t2 = performance.now();
	const ready = waitFor(vm2, /restored-42-ok/);
	vm2.write("echo restored-$((6*7))-ok\n");
	const t3 = await ready;
	console.log(`restore #${i + 1}: decode ${(t1 - t0).toFixed(1)} ms, createKernel ${(t2 - t1).toFixed(1)} ms, first command answered ${(t3 - t0).toFixed(1)} ms after start`);
	vm2.write("poweroff -f\n");
	await vm2.exited;
}
