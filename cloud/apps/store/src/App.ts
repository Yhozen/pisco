// SPDX-License-Identifier: GPL-2.0-or-later
// The store's root: it holds the route, draws the frame (SiteBar, TabBar, SiteFoot) and picks the page.
import { Schema } from "effect";
import { Head, Router, UiSchema } from "effect/ui";
import { Html, HtmlHead } from "effect/ui/html";
import { SiteBar, SiteFoot, TabBar } from "./components/SiteBar.ts";
import { AppPage } from "./pages/AppPage.ts";
import { AppsPage } from "./pages/Apps.ts";
import { CheckPage } from "./pages/Check.ts";
import { GetPage } from "./pages/Get.ts";
import { HomePage } from "./pages/Home.ts";
import { NotFound } from "./pages/NotHere.ts";
import { release } from "./release/current.ts";
import { StoreRoute } from "./routes.ts";

export const AppMessage = UiSchema.TaggedEnum({
  ChangedRoute: { route: StoreRoute },
});

const titles: Record<StoreRoute["_tag"], string | null> = {
  Home: null,
  Apps: "Apps",
  App: "Apps",
  Check: "Do you have the file?",
  Get: "Get PISCO",
  NotFound: "Nothing at this address",
};

// The link of the SiteBar a page is under: an app's page is under Apps.
const sections: Record<StoreRoute["_tag"], StoreRoute["_tag"]> = {
  Home: "Home",
  Apps: "Apps",
  App: "Apps",
  Check: "Check",
  Get: "Get",
  NotFound: "NotFound",
};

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
      SiteBar(h, sections[route._tag]),
      h.main.class("page").children(
        StoreRoute.match(route, {
          Home: () => HomePage(h, { key: "home" }),
          // Keyed by the path alone: what is typed in the search changes the address, and the page must stay.
          Apps: (apps) => AppsPage(h, { key: StoreRoute.printPath(apps), props: { route: apps } }),
          App: (app) => AppPage(h, { key: StoreRoute.printPath(app), props: { name: app.params.name } }),
          Check: () => CheckPage(h, { key: "check" }),
          Get: ({ search }) => GetPage(h, { key: "get", props: { app: search.app, release } }),
          NotFound: () => NotFound(h),
        }),
      ),
      SiteFoot(h),
      TabBar(h, sections[route._tag]),
    ),
});
