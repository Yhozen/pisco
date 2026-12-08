// SPDX-License-Identifier: GPL-2.0-or-later
// The controller mode's row: the focus moves along it, A plays the focused game (its page in this mode, then=play), Y
// opens its page, the menu opens and closes. The pad and the keyboard are the same messages.
import { assert, describe, it } from "@effect/vitest";
import { Effect } from "effect";
import { Router } from "effect/ui";
import { HtmlLocator, HtmlScene } from "effect/ui/html/testing";
import { Story } from "effect/ui/testing";
import { CouchMessage, CouchNoDeps } from "../src/pages/Couch.ts";
import { shelf } from "./fixture.ts";

const key = (k: string) => CouchMessage.PressedKey({ key: k });

const pushed = (s: { readonly pending: ReadonlyArray<{ readonly command: { readonly args: unknown } }> }) =>
  JSON.stringify(s.pending.map(({ command }) => command.args));

describe("the controller mode", () => {
  it.effect("installed first; arrows move the focus, and stop at the ends", () =>
    Effect.gen(function* () {
      const s = (yield* Story.make(CouchNoDeps, {})).loaded("shelf", shelf);
      assert.strictEqual(s.model.focus, 0);

      s.send(key("ArrowLeft"));
      assert.strictEqual(s.model.focus, 0);

      s.send(key("ArrowRight")).send(key("ArrowRight"));
      assert.deepStrictEqual([s.model.focus, s.model.was], [2, 1]);

      s.send(key("End"));
      assert.strictEqual(s.model.focus, 4);
    }),
  );

  it.effect("A plays the focused game: its page in this mode, told to start", () =>
    Effect.gen(function* () {
      const s = (yield* Story.make(CouchNoDeps, {})).loaded("shelf", shelf);
      s.send(key("ArrowRight")).send(key("ArrowRight")).send(key("Enter"));
      assert.match(pushed(s), /paint/);
      assert.match(pushed(s), /"then":"play"/);
      assert.match(pushed(s), /"mode":"tv"/);
      s.expectExact(Router.Push).resolve(Router.Push, "navigated");
    }),
  );

  it.effect("Y opens its page, not told to start; the menu opens, Esc closes it, and the row waits meanwhile", () =>
    Effect.gen(function* () {
      const s = (yield* Story.make(CouchNoDeps, {})).loaded("shelf", shelf);
      s.send(key("y"));
      assert.notMatch(pushed(s), /then/);
      s.expectExact(Router.Push).resolve(Router.Push, "navigated");

      s.send(key("m"));
      assert.isTrue(s.model.menu);
      s.send(key("ArrowRight")).send(key("Enter"));
      assert.deepStrictEqual([s.model.focus, s.pending], [0, []]);
      s.send(key("Escape"));
      assert.isFalse(s.model.menu);
    }),
  );

  it.effect("the focused game is named large, and A says what it does", () =>
    Effect.gen(function* () {
      const s = yield* HtmlScene.make(CouchNoDeps, {});
      s.loaded("shelf", shelf)
        .expect(HtmlLocator.role("heading", { name: "Maze", level: 1 }))
        .toExist()
        .expect(HtmlLocator.role("group", { name: "Your games" }))
        .toHaveText(/Maze 2[\s\S]*Paint[\s\S]*Castle[\s\S]*Pyramid/)
        .fireDocument("keydown", { key: "ArrowRight" })
        .expect(HtmlLocator.role("heading", { name: "Maze 2", level: 1 }))
        .toExist()
        .expect(HtmlLocator.role("button", { name: "Maze 2: Ready" }))
        .toHaveAttribute("aria-current", "true");
    }),
  );
});
