// SPDX-License-Identifier: GPL-2.0-or-later
// The launcher's root: it holds the route, draws the bar and picks the page.
// The real logo (docs/img/pisco.png, 256 px: only scaled down), as in the store's bar.
import logo from "../../../../docs/img/pisco.png";
import { Schema } from "effect";
import { Router, UiSchema } from "effect/ui";
import { Html, HtmlHead } from "effect/ui/html";
import { GamePage } from "./pages/GamePage.ts";
import { Library } from "./pages/Library.ts";
import { LauncherRoute } from "./routes.ts";

export const AppMessage = UiSchema.TaggedEnum({
  ChangedRoute: { route: LauncherRoute },
});

export const App = Html.component({
  name: "App",
  props: Schema.Struct({ route: LauncherRoute }),
  model: Schema.Struct({ route: LauncherRoute }),
  message: AppMessage,
}).make({
  init: ($) => ({ route: $.props.route }),
  update: {
    ChangedRoute: ($, { route }) => $.evolve({ route }),
  },
  subscriptions: ({ model }) => [
    Router.subscription(LauncherRoute, model.route, (route) => AppMessage.ChangedRoute({ route })),
  ],
  head: () => [HtmlHead.lang("en")],
  view: (h, { route }) =>
    h.div(
      h.header.class("page").children(
        h.div.class("launcher-bar").children(
          h.a
            .class("wordmark")
            .attr("href", LauncherRoute.Library.href())
            .children(h.img.attrs({ src: logo, alt: "", width: "28", height: "28" }), "PISCO Play"),
          h.span.class("grow"),
          h.span.class("place").attr("data-place", "machine").children("On this computer"),
        ),
      ),
      h.main.class("page").children(
        LauncherRoute.match(route, {
          Library: () => Library(h, { key: "library" }),
          // Keyed by the game alone: `then=play` leaves the address once it is acted on, and the page stays.
          Game: (game) =>
            GamePage(h, {
              key: `game/${game.params.name}`,
              props: { name: game.params.name, then: game.search.then },
            }),
          NotFound: () =>
            h.div
              .class("shelf-head", "stack")
              .children(
                h.h1.class("t-title").children("Nothing at this address"),
                h.a.class("button").attr("href", LauncherRoute.Library.href()).children("Your games"),
              ),
        }),
      ),
    ),
});
