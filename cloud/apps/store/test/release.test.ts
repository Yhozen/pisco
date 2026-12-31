// SPDX-License-Identifier: GPL-2.0-or-later
// The release a person installs: which one it is, its line, and what it can do.
import { assert, describe, it } from "@effect/vitest";
import { readRelease, versionsIn } from "../src/release/read.ts";
import type { Release } from "../src/release/release.ts";
import { installLine, installLineWindows, startLine } from "../src/release/release.ts";
import { cow, maze } from "./fixture.ts";

const refs = ["v0.2.0-bun.1", "v0.9.0", "doom-touch-2026-12-05", "v0.10.0", "v0.10.0^{}", "v0.2.0"]
  .map((tag) => `003e8fdc29abb880d39a312fd0208b44a1256993fa9f refs/tags/${tag}\n`)
  .join("");

const of = (version: string): Release => ({ version, bytes: { mac: 1, linux: 1, windows: null } });

const lines = (version: string) => [startLine(of(version), cow), startLine(of(version), maze)];

// GitHub, with the files of some releases only.
const github =
  (published: ReadonlyArray<string>, missing = "windows") =>
  async (url: string) => {
    if (url.includes("/info/refs")) {
      return new Response(refs);
    }

    const there = published.some((version) => url.includes(`/download/v${version}/`)) && !url.includes(missing);
    const size = url.includes("arm64") ? "3600000" : "3700000";

    return new Response(null, { status: there ? 200 : 404, headers: { "content-length": size } });
  };

const windowsWithout = async (missing: string) => (await readRelease(github(["0.9.0"], missing))).bytes.windows;

describe("the release", () => {
  it("is a version of pisco, the newest by its numbers, and no picture or experiment", () => {
    assert.deepStrictEqual(versionsIn(refs), ["0.10.0", "0.9.0", "0.2.0"]);
  });

  it("is one whose files are there: a draft's tag is passed over", async () => {
    assert.deepStrictEqual(await readRelease(github(["0.9.0", "0.2.0"])), {
      version: "0.9.0",
      bytes: { mac: 3_700_000, linux: 3_700_000, windows: null },
    });
  });

  it("is for Windows too when it has the installer and the archive for it", async () => {
    assert.strictEqual(await windowsWithout("nothing"), 3_700_000);
    assert.isNull(await windowsWithout("install.ps1"));
    assert.isNull(await windowsWithout("pisco-windows"));
  });

  it("is not made up when there is none", async () => {
    const error = await readRelease(github([])).catch(String);
    assert.strictEqual(error, "Error: https://github.com/Yhozen/pisco has no release of pisco");
  });

  it("is installed by a line that names no version: the latest", () => {
    assert.strictEqual(
      installLine,
      "curl -fsSL https://github.com/Yhozen/pisco/releases/latest/download/install.sh | sh",
    );
    assert.strictEqual(
      installLineWindows,
      "irm https://github.com/Yhozen/pisco/releases/latest/download/install.ps1 | iex",
    );
  });

  it("starts an app with a command it has", () => {
    assert.deepStrictEqual(lines("0.2.0"), ["pisco run cow", null]);
    assert.deepStrictEqual(lines("0.3.0"), ["pisco open cow", "pisco open maze"]);
    assert.deepStrictEqual(lines("0.10.0"), ["pisco open cow", "pisco open maze"]);
    assert.deepStrictEqual(lines("1.0.0"), ["pisco open cow", "pisco open maze"]);
  });
});
