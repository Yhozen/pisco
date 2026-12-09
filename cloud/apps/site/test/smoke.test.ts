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

describe(`the site at ${site}`, () => {
  it.effect("sends its page cross-origin isolated", () => pageIsIsolated(site));
  it.effect("sends the page's logo", () => logoIsServed(site));
  it.effect("sends the smoke test's file whole", () => fileWhole(site));
  it.effect("sends the smoke test's file by range", () => fileByRange(site));
  it.effect("sends the smoke test's file compressed", () => fileCompressed(site));
  // skipped until a release's builder is published and the catalogue names it
  it.effect("sends the builder in a page's list and a module of it, as a module", (context) =>
    Effect.gen(function* () {
      const version = yield* publishedBuilder(site);

      if (version === null) {
        context.skip("the catalogue names no builder yet");

        return;
      }

      yield* builderIsServed(site, version);
    }),
  );
});
