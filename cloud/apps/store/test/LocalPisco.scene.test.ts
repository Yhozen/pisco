// SPDX-License-Identifier: GPL-2.0-or-later
// Finding the PISCO of this computer, without a question the person did not ask for.
import { assert, describe, it } from "@effect/vitest";
import { Effect } from "effect";
import { HtmlLocator, HtmlScene } from "effect/ui/html/testing";
import { Locator } from "effect/ui/testing";
import { AskLocal, ReadMayReach } from "@pisco-cloud/local/probe";
import { LocalPisco } from "../src/local/LocalPisco.ts";

const button = (name: string) => HtmlLocator.role("button", { name });
const region = Locator.attr("aria-live", "polite");

const open = (offer = true) => HtmlScene.make(LocalPisco, { offer });

describe("LocalPisco", () => {
  for (const may of ["granted", "unknown"] as const) {
    it.effect(`looks by itself where nothing is asked of the person (${may}), and says what it found`, () =>
      Effect.gen(function* () {
        const s = yield* open();
        s.mounted(ReadMayReach, may)
          .expect(region)
          .toHaveText("")
          .resolve(AskLocal, "0.3.0")
          .expect(region)
          .toHaveText("PISCO 0.3.0 is running on this computer. You do not need to install it.");
      }),
    );
  }

  it.effect("says nothing when it looked by itself and there is none", () =>
    Effect.gen(function* () {
      const s = yield* open();
      s.mounted(ReadMayReach, "granted").resolve(AskLocal, null).expect(region).toHaveText("");
    }),
  );

  it.effect("waits for a click where the browser would ask, and then answers either way", () =>
    Effect.gen(function* () {
      const s = yield* open();
      s.mounted(ReadMayReach, "prompt");
      assert.deepStrictEqual(s.pending, []);
      s.click(button("Look for it"))
        .resolve(AskLocal, null)
        .expect(region)
        .toHaveText(/^No PISCO answered\./)
        .click(button("Look again"))
        .resolve(AskLocal, "0.3.0")
        .expect(region)
        .toHaveText(/^PISCO 0\.3\.0 is running/);
    }),
  );

  it.effect("offers nothing when the person refused, or when the release cannot answer", () =>
    Effect.gen(function* () {
      const refused = yield* open();
      refused.mounted(ReadMayReach, "denied").expect(HtmlLocator.role("button")).toBeAbsent();

      const old = yield* open(false);
      old.mounted(ReadMayReach, "prompt").expect(HtmlLocator.role("button")).toBeAbsent();
    }),
  );
});
