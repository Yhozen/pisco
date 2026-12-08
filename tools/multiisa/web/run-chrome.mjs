// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Gabriel Perez <gabriel@garox.org>
// Drive the demo page in headless Chrome (playwright-core): load it, wait
// for the shell, optionally run a script (?auto=demo|bench), save
// screenshots, an optional webm recording and the page's timings as JSON.
//   NODE_MODULES=dir node run-chrome.mjs <url> <outdir> <name> [--video] [--chrome PATH]
import { createRequire } from "node:module";
import { mkdirSync, writeFileSync, renameSync } from "node:fs";
import path from "node:path";

const { chromium } = createRequire(path.resolve(process.env.NODE_MODULES ?? "node_modules") + "/")("playwright-core");
const args = process.argv.slice(2);
const [url, outdir, name] = args;
const video = args.includes("--video");
const ci = args.indexOf("--chrome");
const executablePath = ci >= 0 ? args[ci + 1] : "/usr/bin/google-chrome";
mkdirSync(outdir, { recursive: true });
const browser = await chromium.launch({ executablePath, headless: true, args: ["--no-sandbox"] });
const size = { width: 1600, height: 900 };
const ctx = await browser.newContext({ viewport: size, deviceScaleFactor: 1, ...(video ? { recordVideo: { dir: outdir, size } } : {}) });
const page = await ctx.newPage();
const logs = [];
page.on("console", (m) => logs.push(`[${m.type()}] ${m.text()}`));
page.on("pageerror", (e) => logs.push(`[pageerror] ${e.stack ?? e}`));
const tNav = Date.now();
await page.goto(url);
await page.waitForFunction(() => window.__timings?.ready || window.__timings?.error, null, { timeout: 120000 });
await page.waitForTimeout(400);
await page.screenshot({ path: path.join(outdir, `${name}-ready.png`) });
if (url.includes("auto=")) {
	let n = 0;
	const shot = setInterval(() => page.screenshot({ path: path.join(outdir, `${name}-progress-${String(++n).padStart(2, "0")}.png`) }).catch(() => {}), 15000);
	await page.waitForFunction(() => window.__timings?.autoDone, null, { timeout: 900000, polling: 500 });
	clearInterval(shot);
	await page.waitForTimeout(1500);
	await page.screenshot({ path: path.join(outdir, `${name}-done.png`) });
}
const timings = await page.evaluate(() => window.__timings);
const ua = await page.evaluate(() => navigator.userAgent);
writeFileSync(path.join(outdir, `${name}-timings.json`), JSON.stringify({ url, userAgent: ua, wallMs: Date.now() - tNav, timings, logs }, null, 2));
const v = video ? page.video() : null;
await ctx.close();
if (v) renameSync(await v.path(), path.join(outdir, `${name}.webm`));
await browser.close();
console.log(JSON.stringify(timings, null, 2));
if (logs.length) console.log(logs.slice(-30).join("\n"));
