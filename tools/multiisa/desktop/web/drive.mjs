// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Gabriel Perez <gabriel@garox.org>
// The desktop's page in headless Chrome, driven like a user does.
//   node drive.mjs SITE MODULES snapshot   boot from the disk image, open the first windows, start one of every
//                                          program ahead (AHEAD=riscv64: for these ISAs), save the machine as SITE/desktop.snap.gz
//   node drive.mjs SITE MODULES test       check the window manager and the programs; exit status 1 when a check fails
//   node drive.mjs SITE MODULES shot FILE  a picture of the page once its first windows are open
// MODULES: a folder with playwright-core in node_modules. CHROME: the browser (/usr/bin/google-chrome).
import { spawn } from "node:child_process";
import { readFileSync, statSync, writeFileSync } from "node:fs";
import { createRequire } from "node:module";
import path from "node:path";
import { fileURLToPath } from "node:url";

const [site, modules, mode, file] = process.argv.slice(2);
if (!mode) { console.error("usage: node drive.mjs SITE MODULES snapshot|test|shot [FILE]"); process.exit(2); }
const { chromium } = createRequire(path.resolve(modules, "x.js"))("playwright-core");
const port = 20000 + (process.pid % 20000);
const server = spawn(process.execPath, [path.join(path.dirname(fileURLToPath(import.meta.url)), "serve.mjs"), site, String(port)], { stdio: "ignore" });
let browser;
try { browser = await chromium.launch({ executablePath: process.env.CHROME ?? "/usr/bin/google-chrome", args: ["--no-sandbox"] }); } catch (e) { server.kill(); throw e; }
const page = await (await browser.newContext({ viewport: { width: 1440, height: 900 }, permissions: ["clipboard-read", "clipboard-write"] })).newPage();
const said = [];
page.on("console", (m) => said.push(m.text()));
page.on("pageerror", (e) => said.push(`error: ${e.stack}`));
const wait = (ms) => new Promise((r) => setTimeout(r, ms));
const until = (f, arg, timeout = 30000) => page.waitForFunction(f, arg, { timeout, polling: 50 });
const guest = (cmd, user = "player") => page.evaluate(async ([c, user]) => { const r = await __desk.vm.exec("sh", ["-c", c], { user, timeout: 30000 }); return r.stdout + r.stderr; }, [cmd, user]);
async function open(query) {
	for (let i = 0; ; i++) { try { await page.goto(`http://localhost:${port}/?${query}`); break; } catch (e) { if (i > 40) throw e; await wait(100); } }
	await until(() => __desk.desk || __desk.timings.failed, null, 60000);
	if (await page.evaluate(() => __desk.timings.failed)) throw new Error(`Linux did not start\n${said.slice(-20).join("\n")}`);
}
let status = 0;
try {
	if (mode === "snapshot") {
		await open("cold=1");
		await until(() => __desk.timings.opened, null, 60000);
		for (const isa of (process.env.AHEAD ?? "riscv64").split(",")) {
			await page.evaluate((isa) => __desk.setIsa(isa), isa);
			await until((isa) => [...__desk.starts.values()].filter((s) => s.key && s.isa === isa).length >= 6, isa, 90000);
		}
		await wait(1500);
		const saved = await page.evaluate(() => __desk.saved());
		console.log(`${saved.starts.length} programs started ahead\n${await guest("free -m | head -2")}`);
		const [download, bytes] = await Promise.all([page.waitForEvent("download", { timeout: 90000 }), page.evaluate(async () => {
			const bytes = __desk.encodeSnapshot(await __desk.vm.snapshot({ stop: true })), gz = await new Response(new Blob([bytes]).stream().pipeThrough(new CompressionStream("gzip"))).blob();
			Object.assign(document.createElement("a"), { href: URL.createObjectURL(gz), download: "desktop.snap.gz" }).click();
			return bytes.length;
		})]);
		const snap = path.join(site, "desktop.snap.gz"), config = path.join(site, "config.json");
		await download.saveAs(snap);
		writeFileSync(config, `${JSON.stringify({ ...JSON.parse(readFileSync(config, "utf8")), snapshot: "desktop.snap.gz", snapshotBytes: bytes, saved }, null, 1)}\n`);
		console.log(`desktop.snap.gz: ${(statSync(snap).size / 1048576).toFixed(1)} MiB, ${(bytes / 1048576).toFixed(1)} unpacked`);
	} else if (mode === "shot") {
		await open("");
		await until(() => __desk.timings.opened, null, 60000);
		await wait(1000);
		await page.screenshot({ path: file });
		console.log(JSON.stringify(await page.evaluate(() => ({ timings: __desk.timings, opened: __desk.opened }))));
	} else if (mode === "test") {
		await (await import("./test.mjs")).default({ page, open, until, guest, wait, port });
	}
} catch (e) {
	console.error(e);
	console.error(said.slice(-10).join("\n"));
	status = 1;
}
await browser.close();
server.kill();
process.exit(status);
