// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Gabriel Perez <gabriel@garox.org>
// Repeatable start-up timings of the demo page: N fresh headless Chrome
// launches per mode (snapshot restore, gzipped snapshot, cold boot), each
// loading the page once, reading window.__timings, closing. The snapshot mode
// also restores 5 more machines in the same tab once the first is up (?again=5):
// the warm restore, kernel code already compiled. Prints
// min / median / max per measure and writes every run to <out>.json.
//   NODE_MODULES=dir node timings.mjs <base-url> <out-prefix> [runs=5] [--chrome PATH]
import { createRequire } from "node:module";
import { mkdirSync, writeFileSync } from "node:fs";
import path from "node:path";

const { chromium } = createRequire(path.resolve(process.env.NODE_MODULES ?? "node_modules") + "/")("playwright-core");
const args = process.argv.slice(2);
const [base, out] = args;
const runs = Number(args[2] && !args[2].startsWith("--") ? args[2] : 5);
const ci = args.indexOf("--chrome");
const executablePath = ci >= 0 ? args[ci + 1] : "/usr/bin/google-chrome";
const modes = [
	["restore (snapshot)", "?again=5"],
	["restore (gzipped snapshot)", "?snap=gz"],
	["cold boot", "?cold=1"],
];
const all = { base, runs, started: new Date().toISOString(), modes: {} };
for (const [name, q] of modes) {
	const rows = [];
	for (let i = 0; i < runs; i++) {
		const browser = await chromium.launch({ executablePath, headless: true, args: ["--no-sandbox"] });
		const page = await (await browser.newContext({ viewport: { width: 1600, height: 900 } })).newPage();
		await page.goto(base + q);
		await page.waitForFunction((again) => window.__timings?.error || (window.__timings?.ready
			&& (!again || Object.keys(window.__timings).some((k) => k.startsWith("restore again")))), q.includes("again"), { timeout: 120000 });
		rows.push(await page.evaluate(() => window.__timings));
		if (i === 0) all.userAgent = await page.evaluate(() => navigator.userAgent);
		await browser.close();
	}
	all.modes[name] = rows;
}
all.finished = new Date().toISOString();
mkdirSync(path.dirname(path.resolve(out)), { recursive: true });
writeFileSync(out + ".json", JSON.stringify(all, null, 2));
const stat = (xs) => {
	const s = [...xs].sort((a, b) => a - b);
	return { min: s[0], med: s[Math.floor((s.length - 1) / 2)], max: s[s.length - 1] };
};
const lines = [`| mode | measure | min | median | max | runs |`, `|---|---|---|---|---|---|`];
for (const [name, rows] of Object.entries(all.modes)) {
	const keys = Object.keys(rows[0]).filter((k) => typeof rows[0][k] === "number" && !k.startsWith("script start"));
	for (const k of keys) {
		const { min, med, max } = stat(rows.map((r) => r[k]).filter((v) => typeof v === "number"));
		lines.push(`| ${name} | ${k} | ${min.toFixed(1)} | ${med.toFixed(1)} | ${max.toFixed(1)} | ${rows.length} |`);
	}
}
writeFileSync(out + ".md", lines.join("\n") + "\n");
console.log(lines.join("\n"));
