// SPDX-License-Identifier: GPL-2.0-or-later
// Screenshots of the mocks, for docs/design/launcher/shots:
//   node scripts/shoot.mjs <base URL> <out dir> <name>=<path>[@<width>x<height>][!<keys>] ...
// Headless Chrome through its DevTools protocol. Each page settles before the picture; `!<keys>` presses keys first
// (comma-separated: ArrowRight,Enter). What the page logs as an error is printed.
import { spawn } from "node:child_process";
import { mkdtempSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { join } from "node:path";
import { setTimeout as sleep } from "node:timers/promises";

const [base, out, ...shots] = process.argv.slice(2);

// CDP_PORT: another port for Chrome, when two run at once
const port = process.env.CDP_PORT ?? "9333";
const KEYS = { ArrowRight: 39, ArrowLeft: 37, ArrowUp: 38, ArrowDown: 40, Enter: 13, Escape: 27 };

const chrome = spawn(
  process.env.CHROME ?? "google-chrome",
  [
    "--headless=new",
    "--hide-scrollbars",
    `--remote-debugging-port=${port}`,
    "--no-first-run",
    `--user-data-dir=${mkdtempSync(join(tmpdir(), "shoot-"))}`,
    "about:blank",
  ],
  { stdio: "ignore" },
);

const pages = async () => {
  for (let tries = 0; tries < 50; tries++) {
    await sleep(200);
    const answer = await fetch(`http://127.0.0.1:${port}/json`).catch(() => null);

    if (answer !== null) {
      return answer.json();
    }
  }

  throw new Error(`Chrome did not answer on port ${port}`);
};

const page = (await pages()).find((target) => target.type === "page");
const ws = new WebSocket(page.webSocketDebuggerUrl);

await new Promise((resolve) => {
  ws.addEventListener("open", resolve);
});

let id = 0;
const waiting = new Map();

ws.addEventListener("message", (event) => {
  const m = JSON.parse(event.data);

  if (waiting.has(m.id)) {
    waiting.get(m.id)(m.result);
    waiting.delete(m.id);
  }

  if (m.method === "Runtime.exceptionThrown") {
    process.stderr.write(
      `page: ${m.params.exceptionDetails.exception?.description ?? m.params.exceptionDetails.text}\n`,
    );
  }

  if (m.method === "Runtime.consoleAPICalled" && /ERROR/.test(JSON.stringify(m.params.args))) {
    process.stderr.write(`page: ${m.params.args.map((a) => a.value ?? a.description).join(" ")}\n`);
  }
});

const send = (method, params = {}) =>
  new Promise((resolve) => {
    id += 1;
    waiting.set(id, resolve);
    ws.send(JSON.stringify({ id, method, params }));
  });

await send("Runtime.enable");

for (const shot of shots) {
  const [, name, path, width = "1440", height = "900", keys] = shot.match(
    /^([^=]+)=([^@!]+)(?:@(\d+)x(\d+))?(?:!(.+))?$/,
  );

  await send("Emulation.setDeviceMetricsOverride", {
    width: Number(width),
    height: Number(height),
    deviceScaleFactor: 1,
    mobile: false,
  });
  await send("Page.navigate", { url: base + path });
  await sleep(1800);

  for (const key of keys ? keys.split(",") : []) {
    const code = KEYS[key] ?? key.toUpperCase().charCodeAt(0);
    const text = key === "Enter" ? { text: "\r" } : key.length === 1 ? { text: key } : {};

    await send("Input.dispatchKeyEvent", { type: "keyDown", key, windowsVirtualKeyCode: code, ...text });
    await send("Input.dispatchKeyEvent", { type: "keyUp", key, windowsVirtualKeyCode: code });
    await sleep(350);
  }

  await sleep(1400);
  const { data } = await send("Page.captureScreenshot", { format: "webp", quality: 88 });

  writeFileSync(join(out, `${name}.webp`), Buffer.from(data, "base64"));
  process.stdout.write(`${name}\n`);
}

ws.close();

chrome.kill();
