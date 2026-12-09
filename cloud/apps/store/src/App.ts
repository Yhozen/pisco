// SPDX-License-Identifier: GPL-2.0-or-later
// The store's root: it holds the route, draws the frame (SiteBar, TabBar, SiteFoot) and picks the page.
import { Predicate, Schema } from "effect";
import { Head, Router, UiSchema } from "effect/ui";
import { Html, HtmlHead } from "effect/ui/html";
import { SiteBar, SiteFoot, TabBar } from "./components/SiteBar.ts";
import { AppPage } from "./pages/AppPage.ts";
import { AppsPage } from "./pages/Apps.ts";
import { CheckPage } from "./pages/Check.ts";
import { GetPage } from "./pages/Get.ts";
import { BuildInTab, BuildPage } from "./pages/Build.ts";
import { HomePage } from "./pages/Home.ts";
import { LibraryPage } from "./pages/Library.ts";
import { NotFound } from "./pages/NotHere.ts";
import { release } from "./release/current.ts";
import { StoreRoute } from "./routes.ts";
import { arrive, page } from "./ui/style.ts";

export const AppMessage = UiSchema.TaggedEnum({
  ChangedRoute: { route: StoreRoute },
});

const titles: Record<StoreRoute["_tag"], string | null> = {
  Home: null,
  Apps: "Apps",
  App: "Apps",
  Check: "Do you have the file?",
  Get: "Get PISCO",
  Library: "Your library",
  Build: "Building",
  NotFound: "Nothing at this address",
};

// The link of the SiteBar a page is under: an app's page is under Apps.
const sections: Record<StoreRoute["_tag"], StoreRoute["_tag"]> = {
  Home: "Home",
  Apps: "Apps",
  App: "Apps",
  Check: "Check",
  Get: "Get",
  Library: "Library",
  // A build is followed from the library.
  Build: "Library",
  NotFound: "NotFound",
};

// A build in a tab is reached from an app, not from the library on a computer.
const sectionOf = (route: StoreRoute): StoreRoute["_tag"] =>
  Predicate.isTagged(route, "Build") && route.search.where === "web" ? "Apps" : sections[route._tag];

export const App = Html.component({
  name: "App",
  props: Schema.Struct({ route: StoreRoute }),
  model: Schema.Struct({ route: StoreRoute }),
  message: AppMessage,
}).make({
  init: ($) => ({ route: $.props.route }),
  update: {
    ChangedRoute: ($, { route }) => $.evolve({ route }),
  },
  subscriptions: ({ model }) => [
    Router.subscription(StoreRoute, model.route, (route) => AppMessage.ChangedRoute({ route })),
  ],
  head: ({ model }) => {
    const title = titles[model.route._tag];

    return [
      HtmlHead.lang("en"),
      Head.title(title === null ? "PISCO: run anything, anywhere" : `${title} · PISCO`),
      HtmlHead.meta({
        name: "description",
        content: "Programs made for other machines, rebuilt to run in your browser.",
      }),
    ];
  },
  view: (h, { route }) =>
    h.div(
      SiteBar(h, { key: "bar", props: { current: sectionOf(route) } }),
      h.main.class(page).children(
        // A page that comes in rises a little; one whose search changes stays (the key is the path alone)
        h.div
          .key(StoreRoute.printPath(route))
          .class(arrive)
          .children(
            StoreRoute.match(route, {
              Home: () => HomePage(h, { key: "home" }),
              // Keyed by the path alone: what is typed in the search changes the address, and the page must stay.
              Apps: (apps) => AppsPage(h, { key: StoreRoute.printPath(apps), props: { route: apps } }),
              App: (app) => AppPage(h, { key: StoreRoute.printPath(app), props: { name: app.params.name } }),
              Check: () => CheckPage(h, { key: "check" }),
              Get: ({ search }) => GetPage(h, { key: "get", props: { app: search.app, release } }),
              Library: () => LibraryPage(h, { key: "library" }),
              Build: ({ search }) =>
                search.where === "web"
                  ? BuildInTab(h, {
                      key: `build/web/${search.app ?? ""}/${search.input ?? ""}`,
                      props: { app: search.app ?? null, input: search.input ?? null },
                    })
                  : BuildPage(h, {
                      key: `build/${search.job ?? ""}`,
                      props: { job: search.job ?? null, app: search.app ?? null },
                    }),
              NotFound: () => NotFound(h),
            }),
          ),
      ),
      SiteFoot(h),
      TabBar(h, { key: "tabs", props: { current: sectionOf(route) } }),
    ),
});
