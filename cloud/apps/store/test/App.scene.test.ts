// SPDX-License-Identifier: GPL-2.0-or-later
import { describe, it } from "@effect/vitest";
import { Effect } from "effect";
import { HtmlLocator, HtmlScene } from "effect/ui/html/testing";
import { Locator } from "effect/ui/testing";
import { ReadServedHere } from "@pisco-cloud/local/probe";
import { SiteBar, TabBar } from "../src/components/SiteBar.ts";

// The SiteBar's links, found as a person with a screen reader finds them: in the navigation named "Main".
const main = HtmlLocator.role("navigation", { name: "Main" });
const link = (name: string) => Locator.inside(main, HtmlLocator.role("link", { name }));

describe("SiteBar", () => {
  it.effect("the SiteBar links every page of the web and marks the one shown", () =>
    Effect.gen(function* () {
      const s = yield* HtmlScene.make(SiteBar, { current: "Home" });
      s.mounted(ReadServedHere, null)
        .expect(Locator.inside(main, HtmlLocator.role("link")))
        .toHaveCount(4)
        .expect(link("Home"))
        .toHaveAttributes({ href: "/", "aria-current": "page" })
        .expect(link("Apps"))
        .toHaveAttributes({ href: "/apps", "aria-current": false })
        .expect(link("Your file"))
        .toHaveAttribute("href", "/check")
        .expect(link("Get PISCO"))
        .toHaveAttribute("href", "/get")
        .expect(Locator.text("On the web"))
        .toExist();
    }),
  );

  it.effect("on another page, that page is the current one", () =>
    Effect.gen(function* () {
      const s = yield* HtmlScene.make(SiteBar, { current: "Apps" });
      s.mounted(ReadServedHere, null)
        .expect(link("Apps"))
        .toHaveAttribute("aria-current", "page")
        .expect(link("Home"))
        .toHaveAttribute("aria-current", false);
    }),
  );

  it.effect(
    "served by PISCO on a person's computer: Library takes Get PISCO's place, and the bar says where it is",
    () =>
      Effect.gen(function* () {
        const s = yield* HtmlScene.make(SiteBar, { current: "Library" });
        s.mounted(ReadServedHere, "0.3.0")
          .expect(link("Library"))
          .toHaveAttributes({ href: "/library", "aria-current": "page" })
          .expect(link("Get PISCO"))
          .toBeAbsent()
          .expect(HtmlLocator.role("link", { name: "On this computer" }))
          .toHaveAttribute("href", "/library");

        const tabs = yield* HtmlScene.make(TabBar, { current: "Library" });
        tabs
          .mounted(ReadServedHere, "0.3.0")
          .expect(HtmlLocator.role("link", { name: "Library" }))
          .toHaveAttribute("aria-current", "page");
      }),
  );

  it.effect("the wordmark, with the logo, goes home", () =>
    Effect.gen(function* () {
      const s = yield* HtmlScene.make(SiteBar, { current: "Get" });
      s.mounted(ReadServedHere, null)
        .expect(HtmlLocator.role("link", { name: "PISCO" }))
        .toHaveAttribute("href", "/")
        .expect(Locator.inside(HtmlLocator.role("link", { name: "PISCO" }), Locator.tag("img")))
        .toHaveAttribute("alt", "");
    }),
  );
});
