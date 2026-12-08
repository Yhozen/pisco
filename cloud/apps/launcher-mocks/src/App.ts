// SPDX-License-Identifier: GPL-2.0-or-later
// The mocks' root: the route, and the page for it. Each direction is a component of its own.
import { Schema } from "effect";
import { Head, Router, UiSchema } from "effect/ui";
import { Html, HtmlHead } from "effect/ui/html";
import { Cases } from "./directions/Cases.ts";
import { Couch } from "./directions/Couch.ts";
import { Shelf } from "./directions/Shelf.ts";
import { Overview } from "./Overview.ts";
import { MockRoute } from "./routes.ts";

export const AppMessage = UiSchema.TaggedEnum({
  ChangedRoute: { route: MockRoute },
});

export const App = Html.component({
  name: "App",
  props: Schema.Struct({ route: MockRoute }),
  model: Schema.Struct({ route: MockRoute }),
  message: AppMessage,
}).make({
  init: ($) => ({ route: $.props.route }),
  update: {
    ChangedRoute: ($, { route }) => $.evolve({ route }).viewTransition([]),
  },
  subscriptions: ({ model }) => [
    Router.subscription(MockRoute, model.route, (route) => AppMessage.ChangedRoute({ route })),
  ],
  head: () => [HtmlHead.lang("en"), Head.title("PISCO Play: mocks")],
  view: (h, { route }) =>
    MockRoute.match(route, {
      Index: () => Overview(h),
      Shelf: (r) => Shelf(h, { key: "shelf", props: { game: r.search.game, show: r.search.show, p: r.search.p } }),
      Couch: (r) => Couch(h, { key: "couch", props: { game: r.search.game, show: r.search.show, p: r.search.p } }),
      Cases: (r) => Cases(h, { key: "cases", props: { game: r.search.game, show: r.search.show, p: r.search.p } }),
      NotFound: () => Overview(h),
    }),
});
