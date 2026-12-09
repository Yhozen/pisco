// SPDX-License-Identifier: GPL-2.0-or-later
// The home page whole, with its tabs and its Player: an app one click away.
import { layer } from "@effect/vitest";
import { Effect, Layer } from "effect";
import { Router } from "effect/ui";
import { HtmlLocator, HtmlPlay } from "effect/ui/html/testing";
import { Locator, TestHost } from "effect/ui/testing";
import { TabBuild } from "@pisco-cloud/local/TabBuild";
import { App } from "../src/App.ts";
import type { CatalogueApp } from "../src/catalogue/app.ts";
import { Catalogue } from "../src/catalogue/Catalogue.ts";
import { StoreRoute } from "../src/routes.ts";
import { cow, hello, maze, paint } from "./fixture.ts";

const doom: CatalogueApp = { ...maze, name: "doom", title: "Doom" };
const cowsay: CatalogueApp = { ...cow, name: "cowsay", title: "cowsay" };

// In the catalogue and not on this site: it has a card and no tab.
const fastfetch: CatalogueApp = { ...cow, name: "fastfetch", title: "fastfetch", play: null };

const HomeTest = Layer.mergeAll(
  Router.memory({ routes: StoreRoute, url: "/" }),
  Layer.succeed(
    Catalogue,
    Catalogue.of({ apps: Effect.succeed([cowsay, doom, fastfetch, hello, paint]), builder: Effect.succeed(null) }),
  ),
  TabBuild.layerAbsent,
).pipe(Layer.provideMerge(TestHost.layer()));

const tab = (name: string | RegExp) => HtmlLocator.role("tab", { name });
const button = (name: string) => HtmlLocator.role("button", { name });

layer(HomeTest, { buildPerTest: true })("the home page", (it) => {
  it.effect("has the apps of this site behind tabs, the first one ready", () =>
    Effect.gen(function* () {
      const play = yield* HtmlPlay.make(App, Router.props(StoreRoute));
      yield* play.expect(HtmlLocator.role("heading", { level: 1 })).toHaveText("Programs from other machines.");
      yield* play.expect(HtmlLocator.role("tab")).toHaveCount(2);
      yield* play.expect(button("Play Doom")).toExist();
      yield* play.expect(Locator.tag("iframe")).toBeAbsent();
      yield* play.click(button("Play Doom"));
      yield* play.expect(Locator.tag("iframe")).toHaveCount(1);
    }),
  );

  it.effect("the cow says what was written when it starts, and typing does not start it again", () =>
    Effect.gen(function* () {
      const play = yield* HtmlPlay.make(App, Router.props(StoreRoute));
      const words = HtmlLocator.role("textbox", { name: /The cow says/ });
      const src = "/play/1.0.0/?app=cow&embed=1&autostart=1&args=Moo";
      yield* play.click(tab(/^cowsay/));
      yield* play.type(words, "Moo");
      yield* play.click(button("Run cowsay"));
      yield* play.expect(Locator.tag("iframe")).toHaveAttribute("src", src);
      yield* play.type(words, "Moo again");
      yield* play.expect(Locator.tag("iframe")).toHaveAttribute("src", src);
    }),
  );

  it.effect("counts what the catalogue has, without the test programs", () =>
    Effect.gen(function* () {
      const play = yield* HtmlPlay.make(App, Router.props(StoreRoute));
      yield* play.expect(Locator.text("2 apps run from a link. Try one here.")).toExist();
      yield* play.expect(Locator.text("All 4, by system and by how far they are checked")).toExist();
      yield* play.expect(Locator.text("Anything: 3 machines so far")).toExist();
      yield* play.expect(HtmlLocator.role("article")).toHaveCount(3);
    }),
  );
});
