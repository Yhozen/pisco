// SPDX-License-Identifier: GPL-2.0-or-later
// Whether PISCO is on this computer, as a page tells without the browser asking the person: 127.0.0.1 is asked only
// when the browser has allowed this site already (asked otherwise, Chrome would ask the person on every dropped file).
import { assert, describe, it } from "@effect/vitest";
import { Effect } from "effect";
import type { MayReach } from "../src/probe.ts";
import { piscoHereWith } from "../src/probe.ts";

// What serves the page, what the browser allows, what answers at 127.0.0.1; then whether 127.0.0.1 was asked, and
// the answer.
const table: ReadonlyArray<[string | null, MayReach, string | null, boolean, boolean]> = [
  ["0.3.0", "prompt", null, false, true],
  ["0.3.0", "granted", "0.3.0", false, true],
  [null, "granted", "0.3.0", true, true],
  [null, "granted", null, true, false],
  [null, "prompt", "0.3.0", false, false],
  [null, "denied", "0.3.0", false, false],
  [null, "unknown", "0.3.0", false, false],
];

describe("piscoHere", () => {
  it.effect.each(table)(
    "served %s, may reach %s, 127.0.0.1 says %s: asked %s, here %s",
    ([served, may, local, asks, here]) =>
      Effect.gen(function* () {
        let asked = false;

        const answer = yield* piscoHereWith({
          servedHere: Effect.succeed(served),
          mayReach: Effect.succeed(may),
          askLocal: Effect.sync(() => {
            asked = true;

            return local;
          }),
        });

        assert.strictEqual(asked, asks);
        assert.strictEqual(answer, here);
      }),
  );
});
