// SPDX-License-Identifier: GPL-2.0-or-later
// A game's page hands the game to the launcher on this computer, when PISCO answers there, and asks nobody first.
import { assert, describe, it } from "@effect/vitest";
import { Effect } from "effect";
import { HtmlLocator, HtmlScene } from "effect/ui/html/testing";
import { AskLocal, ReadMayReach } from "@pisco-cloud/local/probe";
import { PlayOnComputer } from "../src/local/PlayOnComputer.ts";

const link = (name: string) => HtmlLocator.role("link", { name });

const open = () => HtmlScene.make(PlayOnComputer, { name: "doom", title: "Doom" });

describe("PlayOnComputer", () => {
  it.effect("PISCO answers: the launcher at the game, to start it, and PISCO Play's own link under it", () =>
    Effect.gen(function* () {
      const s = yield* open();
      s.mounted(ReadMayReach, "granted")
        .expect(link("Play on this computer"))
        .toBeAbsent()
        .resolve(AskLocal, "0.3.0")
        .expect(link("Play on this computer"))
        .toHaveAttribute("href", "http://127.0.0.1:7472/launcher/game/doom?then=play")
        .expect(link("Open in PISCO Play, if it is installed"))
        .toHaveAttribute("href", "pisco://play/doom");
    }),
  );

  it.effect("nothing answers: nothing is said", () =>
    Effect.gen(function* () {
      const s = yield* open();
      s.mounted(ReadMayReach, "unknown").resolve(AskLocal, null).expect(HtmlLocator.role("link")).toBeAbsent();
    }),
  );

  it.effect("where the browser would ask the person first, it does not look", () =>
    Effect.gen(function* () {
      const s = yield* open();
      s.mounted(ReadMayReach, "prompt");
      assert.deepStrictEqual(s.pending, []);
      s.expect(HtmlLocator.role("link")).toBeAbsent();
    }),
  );
});
