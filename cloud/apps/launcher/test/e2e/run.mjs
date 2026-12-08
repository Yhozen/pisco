// SPDX-License-Identifier: GPL-2.0-or-later
// The launcher end to end, in headless Chrome (WebGPU on SwiftShader, as tools/run-chrome.mjs runs it) against a real
// `pisco serve` in a PISCO_HOME of its own. Not part of `pnpm test`: it needs pisco built, the launcher built, Chrome,
// and the network for Doom's image. From the repository's root:
//
//   cargo build --release -p pisco -p pisco-lifter
//   (cd cloud && pnpm --filter @pisco-cloud/launcher build)
//   node cloud/apps/launcher/test/e2e/run.mjs
//
// 1. Doom, installed beforehand (pisco install doom --pull): Library, Doom, Play, the player's first frame, timed.
// 2. The chain on a real install: hello32 (in a copy of the catalogue where its type is "game", for this test only):
//    Play, its steps as they come, it runs, it ends with exit 0.
// 3. Cancel midway: hello32 removed, Play, Cancel while it installs: the job is cancelled and nothing of it installed.
//
// Environment: CHROME (default google-chrome), PISCO (default target/release/pisco), KEEP=1 keeps the scratch folder.
import { execFileSync, spawn } from "node:child_process";
import fs from "node:fs";
import os from "node:os";
import path from "node:path";

const root = path.resolve(path.dirname(new URL(import.meta.url).pathname), "../../../../..");
const pisco = process.env.PISCO ?? path.join(root, "target/release/pisco");
const dist = path.join(root, "cloud/apps/launcher/dist");
const scratch = fs.mkdtempSync(path.join(os.tmpdir(), "pisco-launcher-e2e-"));
const home = path.join(scratch, "home");
const port = 7600 + Math.floor(Math.random() * 300);
const origin = `http://127.0.0.1:${port}`;

const failures = [];
const ok = (what, cond, detail = "") => {
  console.log(`${cond ? "ok  " : "FAIL"} ${what}${detail ? `: ${detail}` : ""}`);
  if (!cond) failures.push(what);
};

for (const [what, file] of [["pisco", pisco], ["the launcher's pages", path.join(dist, "index.html")]]) {
  if (!fs.existsSync(file)) {
    console.error(`${what} is not built: ${file} (see the header of this file)`);
    process.exit(2);
  }
}

// The catalogue of this checkout, and a copy of it in which hello32 is a game: the chain's install, small and real.
execFileSync(process.execPath, [path.join(root, "tools/catalogue.mjs"), "--out", path.join(scratch, "catalogue")], {
  stdio: "ignore",
});
const index = JSON.parse(fs.readFileSync(path.join(scratch, "catalogue/index.json"), "utf8"));
for (const app of index.apps) if (app.name === "hello32") app.type = "game";
const catalogue = path.join(scratch, "catalogue/test.json");
fs.writeFileSync(catalogue, JSON.stringify(index));

const env = { ...process.env, PISCO_HOME: home, PISCO_PORT: String(port), PISCO_CATALOGUE: catalogue, PISCO_LAUNCHER: dist };
const run = (...args) => execFileSync(pisco, args, { env, cwd: root, encoding: "utf8", stdio: ["ignore", "pipe", "pipe"] });

let started = performance.now();
run("install", "doom", "--pull");
console.log(`doom pulled in ${((performance.now() - started) / 1000).toFixed(1)} s`);

const server = spawn(pisco, ["serve"], { env, cwd: root, stdio: "ignore" });
for (let i = 0; i < 100; i++) {
  try {
    if ((await fetch(`${origin}/v1/version`)).ok) break;
  } catch {}
  await new Promise((r) => setTimeout(r, 100));
}

const gpu = [
  "--enable-unsafe-webgpu",
  "--enable-features=Vulkan",
  "--use-vulkan=swiftshader",
  "--use-webgpu-adapter=swiftshader",
  "--enable-unsafe-swiftshader",
  "--use-angle=swiftshader",
  "--use-gl=angle",
  "--autoplay-policy=no-user-gesture-required",
];
const debugPort = port + 1000;
const chrome = spawn(
  process.env.CHROME ?? "google-chrome",
  [
    "--headless=new",
    `--remote-debugging-port=${debugPort}`,
    `--user-data-dir=${path.join(scratch, "chrome")}`,
    "--no-first-run",
    "--no-sandbox",
    "--window-size=1280,800",
    ...gpu,
    "about:blank",
  ],
  { stdio: "ignore" },
);

const end = (code) => {
  chrome.kill();
  server.kill();
  if (process.env.KEEP !== "1") fs.rmSync(scratch, { recursive: true, force: true });
  else console.log(`kept ${scratch}`);
  process.exit(code);
};
setTimeout(() => {
  console.error("timed out");
  end(124);
}, 600_000);

let targets;
for (let i = 0; i < 100 && !targets; i++) {
  await new Promise((r) => setTimeout(r, 200));
  try {
    targets = await (await fetch(`http://127.0.0.1:${debugPort}/json`)).json();
  } catch {}
}
const ws = new WebSocket(targets.find((t) => t.type === "page").webSocketDebuggerUrl);
await new Promise((r) => ws.addEventListener("open", r, { once: true }));
let next = 0;
const waiting = new Map();
ws.addEventListener("message", ({ data }) => {
  const m = JSON.parse(data);
  if (m.id !== undefined && waiting.has(m.id)) {
    waiting.get(m.id)(m);
    waiting.delete(m.id);
  }
});
const send = (method, params = {}) =>
  new Promise((resolve) => {
    const id = ++next;
    waiting.set(id, resolve);
    ws.send(JSON.stringify({ id, method, params }));
  });
const evaluate = async (expression) =>
  (await send("Runtime.evaluate", { expression, returnByValue: true, awaitPromise: true })).result?.result?.value;

// The page as a person reads it, and a click on what a person would click: by its text or its accessible name.
const text = () => evaluate("document.body.innerText");
const click = (name) =>
  evaluate(`(() => {
    const all = [...document.querySelectorAll("a, button")];
    const it = all.find((e) => (e.getAttribute("aria-label") ?? e.textContent).trim() === ${JSON.stringify(name)});
    if (!it) return false;
    it.click();
    return true;
  })()`);
const until = async (what, test, seconds = 60) => {
  const from = performance.now();
  while (performance.now() - from < seconds * 1000) {
    const value = await test();
    if (value) return { value, ms: performance.now() - from };
    await new Promise((r) => setTimeout(r, 50));
  }
  throw new Error(`waited ${seconds} s for ${what}; the page says: ${(await text())?.slice(0, 600)}`);
};
const steps = () =>
  evaluate(
    `[...document.querySelectorAll('ol[aria-label^="Installing"] > li')].map((li) => li.querySelector("div > div").firstChild.textContent + ":" + li.dataset.state).join(", ")`,
  );

await send("Page.enable");
await send("Runtime.enable");

try {
  // 1. Doom.
  console.log("\n1. Doom, installed beforehand");
  await send("Page.navigate", { url: `${origin}/launcher/` });
  await until("the library", async () => (await text())?.includes("Your games"));
  const library = await text();
  ok("the library shows Doom as on this computer", /On this computer[\s\S]*Doom/i.test(library));
  ok("checked, isolated", await evaluate("crossOriginIsolated"));
  ok("WebGPU in this window", await evaluate("(async () => !!navigator.gpu && !!(await navigator.gpu.requestAdapter()))()"));
  ok("clicked Doom's page", await click("Doom: its page"));
  await until("Doom's page", async () => (await evaluate("location.pathname")) === "/launcher/game/doom");
  await until("its Play button", () => evaluate(`!!document.querySelector(".play-button")`));
  started = performance.now();
  ok("clicked Play", await click("Play Doom"));
  const first = await until("the first frame", async () => /first picture at ([\d.]+) s/.exec((await text()) ?? "")?.[1], 120);
  ok(
    "the player says first-frame",
    true,
    `${((performance.now() - started) / 1000).toFixed(1)} s from the click to the launcher showing it; the player measured ${first.value} s`,
  );

  // 2. hello32 through the chain.
  console.log("\n2. hello32: the chain on a real install");
  await send("Page.navigate", { url: `${origin}/launcher/game/hello32` });
  await until("hello32's page", () => evaluate(`!!document.querySelector(".play-button")`));
  started = performance.now();
  ok("clicked Play", await click("Play hello"));
  const seen = new Set();
  const done = await until(
    "the end of the run",
    async () => {
      const now = await steps();
      if (now) seen.add(now);
      return /hello has ended, exit (\d+)/.exec((await text()) ?? "")?.[1];
    },
    300,
  );
  console.log(`   steps as they came (${seen.size} different pictures):`);
  for (const s of seen) console.log(`     ${s}`);
  ok("it went through Installing with live steps", [...seen].some((s) => s.includes(":now")));
  ok("it ran and ended with exit 0", done.value === "0", `${((performance.now() - started) / 1000).toFixed(1)} s from the click`);

  // 3. Cancel midway.
  console.log("\n3. hello32 again, cancelled midway");
  run("remove", "hello32");
  await send("Page.navigate", { url: `${origin}/launcher/game/hello32` });
  await until("hello32's page", () => evaluate(`!!document.querySelector(".play-button")`));
  ok("clicked Play", await click("Play hello"));
  await until("a step running", async () => (await steps())?.includes(":now"), 60);
  await until("Cancel to be offered", () => evaluate(`[...document.querySelectorAll("button")].some((b) => b.textContent === "Cancel" && !b.disabled)`));
  const at = await steps();
  ok("clicked Cancel", await click("Cancel"), `while ${at}`);
  await until("the stop", async () => (await text())?.includes("Stopped. What was done is kept"), 60);
  const jobs = await (await fetch(`${origin}/v1/jobs`)).json();
  const last = jobs.jobs.at(-1);
  ok("the job is cancelled", last?.state === "cancelled", `${last?.id}: ${last?.state}`);
  const apps = await (await fetch(`${origin}/v1/apps`)).json();
  ok("hello32 is not installed", !apps.apps.some((a) => a.name === "hello32"));
  ok("nothing of it in the store", !fs.existsSync(path.join(home, "apps/hello32")));
  const left = fs.existsSync(path.join(home, "tmp")) ? fs.readdirSync(path.join(home, "tmp")) : [];
  ok("nothing half made left in tmp", left.length === 0, left.join(", "));
} catch (error) {
  ok(String(error.message), false);
}

console.log(failures.length === 0 ? "\nall passed" : `\n${failures.length} failed`);
end(failures.length === 0 ? 0 : 1);
