// SPDX-License-Identifier: GPL-2.0-or-later
import { describe, it } from "@effect/vitest";
import { Effect } from "effect";
import { HtmlLocator, HtmlScene } from "effect/ui/html/testing";
import { Locator } from "effect/ui/testing";
import { App } from "../src/App.ts";
import { StoreRoute } from "../src/routes.ts";

// The SiteBar's links, found as a person with a screen reader finds them: in the navigation named "Main".
const main = HtmlLocator.role("navigation", { name: "Main" });
const link = (name: string) => Locator.inside(main, HtmlLocator.role("link", { name }));

describe("App", () => {
  it.effect("the SiteBar links every page of the web and marks the one shown", () =>
    Effect.gen(function* () {
      const s = yield* HtmlScene.make(App, { route: StoreRoute.Home() });
      s.expect(Locator.inside(main, HtmlLocator.role("link")))
        .toHaveCount(4)
        .expect(link("Home"))
        .toHaveAttributes({ href: "/", "aria-current": "page" })
        .expect(link("Apps"))
        .toHaveAttributes({ href: "/apps", "aria-current": false })
        .expect(link("Your file"))
        .toHaveAttribute("href", "/check")
        .expect(link("Get PISCO"))
        .toHaveAttribute("href", "/get");
    }),
  );

  it.effect("on another page, that page is the current one", () =>
    Effect.gen(function* () {
      const s = yield* HtmlScene.make(App, { route: StoreRoute.Apps() });
      s.expect(link("Apps"))
        .toHaveAttribute("aria-current", "page")
        .expect(link("Home"))
        .toHaveAttribute("aria-current", false);
    }),
  );

  it.effect("the wordmark, with the logo, goes home", () =>
    Effect.gen(function* () {
      const s = yield* HtmlScene.make(App, { route: StoreRoute.Get() });
      s.expect(HtmlLocator.role("link", { name: "PISCO" }))
        .toHaveAttribute("href", "/")
        .expect(Locator.inside(HtmlLocator.role("link", { name: "PISCO" }), Locator.tag("img")))
        .toHaveAttribute("alt", "");
    }),
  );
});
