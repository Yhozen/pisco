// SPDX-License-Identifier: GPL-2.0-or-later
// The library's groups, and the pad, as pure functions.
import { assert, describe, it } from "@effect/vitest";
import type { PadSnapshot } from "../src/pad/pad.ts";
import { padActions, released } from "../src/pad/pad.ts";
import { grouped, shelve } from "../src/shelf/shelf.ts";
import { castle, kernel, maze, paint, pyramid, shelf } from "./fixture.ts";

describe("the shelf", () => {
  it("games only; installed first, then by what a click takes; what no click can get is left out", () => {
    assert.deepStrictEqual(
      grouped(shelf).map(({ games, id }) => [id, ...games.map(({ app }) => app.name)]),
      [
        ["installed", "maze"],
        ["ready", "maze2"],
        ["free", "paint"],
        ["steam", "castle"],
        ["yours", "pyramid"],
      ],
    );
  });

  it("is made of the catalogue's games, what PISCO has installed, and what Steam has", () => {
    const program = { ...maze, name: "cow", type: "program" as const };

    const made = shelve(
      [maze, program, paint, pyramid, castle, kernel],
      [{ name: "maze", play: "/play/0.3.0/?app=maze" }, { name: "cow" }],
      {
        libraries: [],
        apps: [
          { app: "castle", input: "rom", found: { path: "/steam/castle" } },
          { app: "pyramid", input: "rom", found: null },
        ],
      },
    );

    assert.deepStrictEqual(
      made.map(({ app, inSteam, installed }) => [app.name, installed?.play ?? null, inSteam]),
      [
        ["maze", "/play/0.3.0/?app=maze", false],
        ["paint", null, false],
        ["pyramid", null, false],
        ["castle", null, true],
        ["kernel", null, false],
      ],
    );
  });
});

const pad = (pressed: ReadonlyArray<number>, axes: ReadonlyArray<number> = [0, 0]): PadSnapshot => ({
  buttons: Array.from({ length: 17 }, (_, i) => pressed.includes(i)),
  axes,
});

describe("the pad", () => {
  it("a button counts when it goes down, not while it is held", () => {
    assert.deepStrictEqual(padActions(released, pad([13])), ["down"]);
    assert.deepStrictEqual(padActions(pad([13]), pad([13])), []);
    assert.deepStrictEqual(padActions(pad([13]), pad([])), []);
    assert.deepStrictEqual(padActions(pad([]), pad([0])), ["press"]);
    assert.deepStrictEqual(padActions(pad([]), pad([1])), ["back"]);
    assert.deepStrictEqual(padActions(pad([]), pad([12, 15])), ["up", "right"]);
  });

  it("the left stick moves past the line once; resting near it does not repeat", () => {
    assert.deepStrictEqual(padActions(pad([]), pad([], [0, 0.8])), ["down"]);
    assert.deepStrictEqual(padActions(pad([], [0, 0.8]), pad([], [0, 0.9])), []);
    // Back a little, not under the lower line: still pushed.
    assert.deepStrictEqual(padActions(pad([], [0, 0.5]), pad([], [0, 0.8])), []);
    assert.deepStrictEqual(padActions(pad([], [0, 0.1]), pad([], [0, 0.8])), ["down"]);
    assert.deepStrictEqual(padActions(pad([]), pad([], [-0.9, 0])), ["left"]);
  });

  it("the d-pad and the stick the same way are one move", () => {
    assert.deepStrictEqual(padActions(pad([]), pad([14], [-0.9, 0])), ["left"]);
  });

  it("no pad is no action", () => {
    assert.deepStrictEqual(padActions(released, released), []);
  });
});
