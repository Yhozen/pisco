// SPDX-License-Identifier: GPL-2.0-or-later
import { describe, it } from "@effect/vitest";
import { Effect } from "effect";
import {
  builderIsServed,
  fileByRange,
  fileCompressed,
  fileWhole,
  logoIsServed,
  pageIsIsolated,
  publishedBuilder,
} from "./smoke-checks.ts";

const site = (process.env["PISCO_SITE"] ?? "https://pisco.rccpr.tech").replace(/\/$/, "");

// The builder the catalogue names, read before the tests are collected: none (or no catalogue) skips its test.
const builder = await Effect.runPromise(publishedBuilder(site).pipe(Effect.orElseSucceed(() => null)));

describe(`the site at ${site}`, () => {
  it.effect("sends its page cross-origin isolated", () => pageIsIsolated(site));
  it.effect("sends the page's logo", () => logoIsServed(site));
  it.effect("sends the smoke test's file whole", () => fileWhole(site));
  it.effect("sends the smoke test's file by range", () => fileByRange(site));
  it.effect("sends the smoke test's file compressed", () => fileCompressed(site));
  it.effect.skipIf(builder === null)(
    "sends the builder in a page: its list, a module as application/wasm, its page (once the catalogue names it)",
    () => builderIsServed(site, builder ?? ""),
  );
});
