// SPDX-License-Identifier: GPL-2.0-or-later
// The library's groups, and the pad, as pure functions.
import { assert, describe, it } from "@effect/vitest";
import type { PadSnapshot } from "../src/pad/pad.ts";
import { padActions, released } from "../src/pad/pad.ts";
import { grouped, inOrder, missing, rows, shelve } from "../src/shelf/shelf.ts";
import { castle, inSteam, kernel, maze, paint, pyramid, shelf, temple } from "./fixture.ts";

// The group of the game of two parts, with each part in Steam here or not.
const groupWith = (data: "found" | "none", engine: "found" | "none") =>
  grouped(
    shelve([temple], [], {
      libraries: [],
      apps: [
        inSteam("temple", "data", data),
        inSteam("temple", "engine", engine),
        // Another game's input of the same name does not count.
        inSteam("castle", "engine", "found"),
      ],
    }),
  ).map(({ id }) => id);

// Each group, and the names in it.
const idsOf = (made: ReturnType<typeof shelve>) =>
  grouped(made).map(({ games, id }) => [id, ...games.map(({ app }) => app.name)]);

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

  it("rows: a group of four or more has its own; the smaller ones go together, where the first of them was", () => {
    const yours = [1, 2, 3, 4].map((n) => ({
      app: { ...pyramid, name: `pyramid${n}`, title: `Pyramid ${n}` },
      installed: null,
      steam: [],
    }));

    assert.deepStrictEqual(
      rows([...shelf, ...yours]).map(({ games, id }) => [id, ...games.map(({ app }) => app.name)]),
      [
        ["more", "maze2", "paint", "castle"],
        ["yours", "pyramid", "pyramid1", "pyramid2", "pyramid3", "pyramid4"],
      ],
    );
    assert.deepStrictEqual(
      inOrder(shelf).map(({ app }) => app.name),
      ["maze", "maze2", "paint", "castle", "pyramid"],
    );
  });

  it("is made of the catalogue's games, what PISCO has installed, and what Steam has", () => {
    const program = { ...maze, name: "cow", type: "program" as const };

    const made = shelve(
      [maze, program, paint, pyramid, castle, kernel],
      [{ name: "maze", play: "/play/0.3.0/?app=maze" }, { name: "cow" }],
      {
        libraries: [],
        apps: [inSteam("castle", "rom", "found"), inSteam("pyramid", "rom", "none")],
      },
    );

    assert.deepStrictEqual(
      made.map(({ app, installed, steam }) => [
        app.name,
        installed?.play ?? null,
        steam.map(({ found, input }) => [input, found?.path ?? null]),
      ]),
      [
        ["maze", "/play/0.3.0/?app=maze", []],
        ["paint", null, []],
        ["pyramid", null, [["rom", null]]],
        ["castle", null, [["rom", "/steam/castle"]]],
        ["kernel", null, []],
      ],
    );
  });

  it("a PISCO that builds nothing: what is pulled is ready, what must be built is another computer's, installed or not", () => {
    const steam = { libraries: [], apps: [inSteam("castle", "rom", "found")] };
    const games = [maze, paint, pyramid, castle, kernel];
    assert.deepStrictEqual(idsOf(shelve(games, [{ name: "pyramid" }], steam, false)), [
      ["installed", "pyramid"],
      ["ready", "maze"],
      ["elsewhere", "paint", "castle"],
    ]);
    assert.deepStrictEqual(idsOf(shelve(games, [{ name: "pyramid" }], steam)), [
      ["installed", "pyramid"],
      ["ready", "maze"],
      ["free", "paint"],
      ["steam", "castle"],
    ]);
  });

  it("knows which installed game PISCO plays in a window of its own", () => {
    const made = shelve([maze, paint], [{ name: "maze", play: "/play/?app=maze", window: true }, { name: "paint" }], {
      libraries: [],
      apps: [],
    });

    assert.deepStrictEqual(
      made.map(({ installed }) => installed?.window),
      [true, false],
    );
  });

  it("a game of two parts in Steam is there when both are; with one of them it still needs the other", () => {
    assert.deepStrictEqual(groupWith("found", "found"), ["steam"]);
    assert.deepStrictEqual(groupWith("found", "none"), ["yours"]);
    assert.deepStrictEqual(groupWith("none", "found"), ["yours"]);
    assert.deepStrictEqual(groupWith("none", "none"), ["yours"]);
  });

  it("a part in Steam next to a file that is not Steam's: the file is still to get", () => {
    const disc = { id: "disc", kind: "file", file: "disc.iso", how: "yours", sha256: null, size: null } as const;
    const game = { ...temple, inputs: [...temple.inputs, disc] };
    const steam = [inSteam("temple", "data", "found"), inSteam("temple", "engine", "found")];

    assert.deepStrictEqual(
      missing({ app: game, installed: null, steam }).map(({ id }) => id),
      ["disc"],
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
    assert.deepStrictEqual(padActions(pad([]), pad([3])), ["details"]);
    assert.deepStrictEqual(padActions(pad([]), pad([9])), ["menu"]);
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
