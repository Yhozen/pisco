// SPDX-License-Identifier: GPL-2.0-or-later
import { assert, describe, it, layer } from "@effect/vitest";
import { Effect, Layer } from "effect";
import { Router } from "effect/ui";
import { HtmlCommand } from "effect/ui/html";
import { HtmlLocator, HtmlPlay, HtmlScene } from "effect/ui/html/testing";
import { Locator, TestHost } from "effect/ui/testing";
import { App } from "../src/App.ts";
import { AppsPageNoDeps } from "../src/pages/Apps.ts";
import { StoreRoute } from "../src/routes.ts";
import { apps, CatalogueFixture } from "./fixture.ts";

const button = (name: string) => HtmlLocator.role("button", { name });
const cards = HtmlLocator.role("article");

// The test programs' cards too: they are in a closed <details>, which a query leaves out unless asked.
const everyCard = HtmlLocator.role("article", { hidden: true });
const search = HtmlLocator.role("searchbox", { name: "Search apps" });

describe("AppsPage", () => {
  it.effect("shows every app, with the counts of the catalogue", () =>
    Effect.gen(function* () {
      const s = yield* HtmlScene.make(AppsPageNoDeps, { route: StoreRoute.Apps() });
      s.loaded("apps", apps)
        .expect(cards)
        .toHaveCount(5)
        .expect(everyCard)
        .toHaveCount(6)
        .expect(button("All 5"))
        .toHaveAttribute("aria-pressed", "true")
        .expect(button("Runs here 2"))
        .toHaveAttribute("aria-pressed", "false")
        .expect(button("Games 3"))
        .toExist()
        .expect(HtmlLocator.role("link", { name: "Maze" }))
        .toHaveAttribute("href", "/apps/maze");
    }),
  );

  it.effect("the / key goes to the search", () =>
    Effect.gen(function* () {
      const s = yield* HtmlScene.make(AppsPageNoDeps, { route: StoreRoute.Apps() });
      s.loaded("apps", apps)
        .fireDocument("keydown", { key: "/" })
        .expectDefaultPrevented()
        .resolve(HtmlCommand.Focus, { found: true });
    }),
  );
});

const AppTest = Layer.mergeAll(Router.memory({ routes: StoreRoute, url: "/apps?system=a2600" }), CatalogueFixture).pipe(
  Layer.provideMerge(TestHost.layer()),
);

layer(AppTest, { buildPerTest: true })("the catalogue's filters, in the address", (it) => {
  const address = Effect.map(Router.Router, (router) => router.location().url);

  it.effect("start from the address, change it, and are cleared together", () =>
    Effect.gen(function* () {
      const play = yield* HtmlPlay.make(App, Router.props(StoreRoute));
      yield* play.expect(cards).toHaveCount(1);
      yield* play.expect(button("Atari 2600")).toHaveAttribute("aria-pressed", "true");

      yield* play.click(button("Xbox Series"));
      yield* play.expect(cards).toHaveCount(2);
      yield* play.click(button("Atari 2600"));
      assert.strictEqual(yield* address, "/apps?system=xbox");

      yield* play.click(button("Your copy 1"));
      yield* play.type(search, "nothing like it");
      yield* play.expect(cards).toHaveCount(0);

      yield* play.click("Show every app");
      yield* play.expect(everyCard).toHaveCount(6);
      yield* play.expect(search).toHaveValue("");
      assert.strictEqual(yield* address, "/apps");
    }),
  );

  it.effect("a card's page is under Apps", () =>
    Effect.gen(function* () {
      const play = yield* HtmlPlay.make(App, Router.props(StoreRoute));
      const router = yield* Router.Router;
      yield* router.push(StoreRoute.App({ params: { name: "pyramid" } }));
      yield* play.expect(HtmlLocator.role("heading", { level: 1 })).toHaveText("Pyramid");
      yield* play
        .expect(
          Locator.inside(HtmlLocator.role("navigation", { name: "Main" }), HtmlLocator.role("link", { name: "Apps" })),
        )
        .toHaveAttribute("aria-current", "page");
      assert.strictEqual(play.root.head().title, "Pyramid · PISCO");
    }),
  );
});
