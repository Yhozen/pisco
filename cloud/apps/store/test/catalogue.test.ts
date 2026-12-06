// SPDX-License-Identifier: GPL-2.0-or-later
import { assert, describe, it } from "@effect/vitest";
import { Effect } from "effect";
import type { Filters } from "../src/catalogue/browse.ts";
import { find } from "../src/catalogue/browse.ts";
import { readIndex } from "../src/catalogue/Catalogue.ts";
import { aboutMinutes, fileSize, mb, sentence, systemOf, systemsOf } from "../src/catalogue/words.ts";
import { apps, cow, maze } from "./fixture.ts";

const everything: Filters = { q: "", kind: "all", type: "all", systems: [] };

const names = (filters: Partial<Filters>) =>
  find(apps, { ...everything, ...filters }).groups.map(({ kind, apps: group }) => [
    kind,
    ...group.map(({ name }) => name),
  ]);

describe("reading index.json", () => {
  const entry = { ...maze, source: "official", a_field_of_tomorrow: 1 };

  it.effect("ignores what it does not know, and leaves out apps that are not official", () =>
    Effect.gen(function* () {
      const read = yield* readIndex({
        schema: 1,
        pisco: "1.0.0",
        apps: [entry, { name: "@someone/app", source: "git:https://example.org/x@0" }],
      });

      assert.deepStrictEqual(read, [maze]);
    }),
  );

  it.effect("refuses a schema it does not know", () =>
    Effect.gen(function* () {
      const error = yield* Effect.flip(readIndex({ schema: 2, apps: [entry] }));
      assert.strictEqual(error._tag, "CatalogueUnreadable");
    }),
  );
});

describe("finding an app", () => {
  it("groups by what an app needs; a game goes before a program checked as far", () => {
    assert.deepStrictEqual(names({}), [
      ["here", "maze", "cow"],
      ["free", "paint"],
      ["yours", "pyramid"],
      ["later", "kernel"],
    ]);
  });

  it("the best checked go first", () => {
    const plays = {
      ...cow,
      name: "best",
      checked: { level: "plays" as const, note: null, oracle: "Linux", date: null },
    };

    const found = find([maze, plays], everything);
    assert.deepStrictEqual(
      found.groups.flatMap((group) => group.apps.map(({ name }) => name)),
      ["best", "maze"],
    );
  });

  it("needs every word, in any of the fields a person knows an app by", () => {
    assert.deepStrictEqual(names({ q: " ATARI  1984 " }), [["yours", "pyramid"]]);
    assert.deepStrictEqual(names({ q: "atari 1993" }), []);
  });

  it("several machines are either of them; the other filters narrow", () => {
    assert.deepStrictEqual(names({ systems: ["xbox", "a2600"] }), [
      ["here", "maze"],
      ["yours", "pyramid"],
    ]);
    assert.deepStrictEqual(names({ systems: ["xbox", "a2600"], kind: "yours" }), [["yours", "pyramid"]]);
    assert.deepStrictEqual(names({ type: "program", kind: "here" }), [["here", "cow"]]);
  });

  it("test programs are apart, and gone while a person searches", () => {
    assert.deepStrictEqual(
      find(apps, everything).tests.map(({ name }) => name),
      ["hello"],
    );
    assert.deepStrictEqual(find(apps, { ...everything, q: "hello" }), { groups: [], tests: [] });
  });
});

describe("the words", () => {
  it("a size, a time, a note", () => {
    assert.deepStrictEqual([mb(9_580_000), mb(58_215_165)], ["9.6 MB", "58 MB"]);
    assert.deepStrictEqual([0, 8192, 58_215_165, 3_221_225_472].map(fileSize), ["0 KB", "9 KB", "58 MB", "3.2 GB"]);
    assert.deepStrictEqual([aboutMinutes(705), aboutMinutes(20)], ["about 12 minutes", "about a minute"]);
    assert.deepStrictEqual([sentence("into level 2"), sentence("Done.")], ["Into level 2.", "Done."]);
  });

  it("a machine the store does not know keeps the catalogue's name, after the known ones", () => {
    const strange = { ...cow, platform: "amiga" };
    assert.strictEqual(systemOf(strange).label, "amiga");
    assert.deepStrictEqual(
      systemsOf([strange, ...apps]).map(({ id }) => id),
      ["xbox", "win32", "linux", "a2600", "amiga"],
    );
  });
});
