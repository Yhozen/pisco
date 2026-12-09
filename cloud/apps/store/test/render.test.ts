// SPDX-License-Identifier: GPL-2.0-or-later
// What a person with scripts off gets: the prerendered HTML alone.
import { assert, describe, it } from "@effect/vitest";
import { Effect } from "effect";
import { Router } from "effect/ui";
import { HtmlServer } from "effect/ui/html";
import { App } from "../src/App.ts";
import { StoreRoute } from "../src/routes.ts";
import { CatalogueFixture } from "./fixture.ts";

const render = (route: StoreRoute) =>
  HtmlServer.renderToHtml(App, { route }, { static: true }).pipe(
    Effect.provide([Router.memory({ routes: StoreRoute, url: StoreRoute.print(route) }), CatalogueFixture]),
  );

describe("the prerendered page", () => {
  it.effect("has the bar's links, the page's words and its title, with no script", () =>
    Effect.gen(function* () {
      const page = yield* render(StoreRoute.Home());
      assert.match(page.html, /<a [^>]*href="\/apps"[^>]*>Apps<\/a>/);
      assert.match(page.html, /<a [^>]*href="\/" aria-current="page"[^>]*>Home<\/a>/);
      assert.include(page.html, "Programs from other machines.");
      assert.include(page.head, "<title data-eui>PISCO: run anything, anywhere</title>");
      assert.include(page.htmlAttributes, 'lang="en"');
    }),
  );

  it.effect("the file check lists the files it knows, without a script", () =>
    Effect.gen(function* () {
      const page = yield* render(StoreRoute.Check());
      assert.include(page.html, "Paint.exe · 58 MB");
      assert.include(page.head, "Do you have the file? · PISCO");
    }),
  );

  it.effect("the catalogue and an app's page are whole without a script", () =>
    Effect.gen(function* () {
      const list = yield* render(StoreRoute.Apps());
      assert.match(list.html, /<a [^>]*href="\/apps\/maze"[^>]*>Maze<\/a>/);
      assert.include(list.head, "<title data-eui>Apps · PISCO</title>");

      const app = yield* render(StoreRoute.App({ params: { name: "paint" } }));
      assert.include(app.html, "Free from The School");
      assert.include(app.head, "<title data-eui>Paint · PISCO</title>");
    }),
  );

  it.effect("/build, the page every build's address is served, says nothing before the browser reads the address", () =>
    Effect.gen(function* () {
      const page = yield* render(StoreRoute.Build({ search: {} }));
      assert.notInclude(page.html, "names no build");
      assert.notInclude(page.html, "Building on this computer");
    }),
  );

  it.effect("the page for an address with no file says so, and has what the browser finds it by", () =>
    Effect.gen(function* () {
      const page = yield* render(StoreRoute.NotFound({ params: { "*": "404" } }));
      assert.include(page.html, 'id="not-found"');
      assert.include(page.html, "Nothing at this address");
    }),
  );
});
