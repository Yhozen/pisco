// SPDX-License-Identifier: GPL-2.0-or-later
import { describe, it } from "@effect/vitest";
import { fileByRange, fileCompressed, fileWhole, logoIsServed, pageIsIsolated } from "./smoke-checks.ts";

const site = (process.env["PISCO_SITE"] ?? "https://pisco.rccpr.tech").replace(/\/$/, "");

describe(`the site at ${site}`, () => {
  it.effect("sends its page cross-origin isolated", () => pageIsIsolated(site));
  it.effect("sends the page's logo", () => logoIsServed(site));
  it.effect("sends the smoke test's file whole", () => fileWhole(site));
  it.effect("sends the smoke test's file by range", () => fileByRange(site));
  it.effect("sends the smoke test's file compressed", () => fileCompressed(site));
});
