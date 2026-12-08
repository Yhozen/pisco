// SPDX-License-Identifier: GPL-2.0-or-later
// The launcher's root: it holds the route and picks the page. The pages for a mouse sit under a bar; the controller
// mode's (/tv, and a game's page with `mode=tv`) have the whole window.
// The real logo (docs/img/pisco.png, 256 px: only scaled down), as in the store's bar.
import logo from "../../../../docs/img/pisco.png";
import { Schema } from "effect";
import { Router, UiSchema } from "effect/ui";
import { Html, HtmlHead } from "effect/ui/html";
import { Couch } from "./pages/Couch.ts";
import { GamePage } from "./pages/GamePage.ts";
import { Library } from "./pages/Library.ts";
import { LauncherRoute } from "./routes.ts";

export const AppMessage = UiSchema.TaggedEnum({
  ChangedRoute: { route: LauncherRoute },
});

const tvOf = (route: LauncherRoute) =>
  LauncherRoute.match(route, {
    Library: () => false,
    Tv: () => true,
    Game: (game) => game.search.mode === "tv",
    NotFound: () => false,
  });

export const App = Html.component({
  name: "App",
  props: Schema.Struct({ route: LauncherRoute }),
  model: Schema.Struct({ route: LauncherRoute }),
  message: AppMessage,
}).make({
  init: ($) => ({ route: $.props.route }),
  update: {
    // Between the controller mode's pages, the browser cross-fades.
    ChangedRoute: ($, { route }) =>
      tvOf($.model.route) && tvOf(route) ? $.evolve({ route }).viewTransition([]) : $.evolve({ route }),
  },
  subscriptions: ({ model }) => [
    Router.subscription(LauncherRoute, model.route, (route) => AppMessage.ChangedRoute({ route })),
  ],
  head: () => [HtmlHead.lang("en")],
  view: (h, { route }) => {
    const page = LauncherRoute.match(route, {
      Library: () => Library(h, { key: "library" }),
      Tv: () => Couch(h, { key: "tv" }),
      // Keyed by the game alone: `then=play` leaves the address once it is acted on, and the page stays.
      Game: (game) =>
        GamePage(h, {
          key: `game/${game.params.name}/${game.search.mode ?? "desk"}`,
          props: { name: game.params.name, then: game.search.then, tv: game.search.mode === "tv" },
        }),
      NotFound: () =>
        h.div
          .class("py-16")
          .children(
            h.h1.class("m-0 text-4xl font-black tracking-tight").children("Nothing at this address"),
            h.a.class("mt-4 inline-block text-ink-2").attr("href", LauncherRoute.Library.href()).children("Your games"),
          ),
    });

    if (tvOf(route)) {
      return h.div.class("min-h-dvh bg-night text-ink").children(page);
    }

    return h.div.class("min-h-dvh bg-night text-ink").children(
      h.header.class("sticky top-0 z-30 border-b border-white/5 bg-night/80 backdrop-blur-xl").children(
        h.div.class("mx-auto flex h-16 max-w-[90rem] items-center gap-8 px-10").children(
          h.a
            .class("flex items-center gap-2.5 text-lg font-bold text-ink no-underline")
            .attr("href", LauncherRoute.Library.href())
            .children(h.img.class("size-7").attrs({ src: logo, alt: "", width: "28", height: "28" }), "PISCO Play"),
          h.nav
            .class("flex gap-1")
            .attr("aria-label", "Modes")
            .children(
              h.a
                .class("rounded-lg bg-white/8 px-4 py-2 font-semibold text-ink no-underline")
                .attrs({
                  href: LauncherRoute.Library.href(),
                  "aria-current": LauncherRoute.isAnyOf(["Library"])(route) ? "page" : undefined,
                })
                .children("Library"),
              h.a
                .class("rounded-lg px-4 py-2 font-semibold text-ink-2 no-underline transition-colors hover:text-ink")
                .attr("href", LauncherRoute.Tv.href())
                .children("Controller mode"),
            ),
          h.span.class("flex-1"),
          h.span
            .class("flex items-center gap-2 text-sm text-muted")
            .attr("data-place", "machine")
            .children(h.span.class("size-2 rounded-full bg-installed").attr("aria-hidden", "true"), "On this computer"),
        ),
      ),
      h.main.class("mx-auto max-w-[90rem] px-10").children(page),
    );
  },
});
