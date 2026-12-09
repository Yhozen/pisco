// SPDX-License-Identifier: GPL-2.0-or-later
// The browser adopts the prerendered page: the same App, the route read from the address.
import { Effect, Layer, Option, Schema } from "effect";
import { FetchHttpClient } from "effect/http";
import { Router } from "effect/ui";
import { BrowserHost, BrowserRouter, HtmlHydrate } from "effect/ui/html";
import { App } from "./App.ts";
import { TabBuild } from "@pisco-cloud/local/TabBuild";
import { Sha256 } from "../../../../web/sha256.mjs";
import { Catalogue } from "./catalogue/Catalogue.ts";
import { notFoundId } from "./pages/NotHere.ts";
import { StoreRoute } from "./routes.ts";

const app = document.getElementById("app");

const state = Schema.decodeUnknownSync(Schema.fromJsonString(Schema.Record(Schema.String, Schema.Unknown)))(
  document.getElementById("state")?.textContent ?? "{}",
);

// 404.html at the address of one of our pages: an app that was added to the catalogue after the pages were made. There
// is nothing to adopt, so its page is drawn here, from the site's catalogue.
const isUnmade = (): boolean =>
  document.getElementById(notFoundId) !== null &&
  Option.exists(StoreRoute.parse(location.pathname + location.search), ({ _tag }) => _tag !== "NotFound");

const start = (container: HTMLElement) => {
  if (!isUnmade()) {
    return HtmlHydrate.hydrate(App, Router.props(StoreRoute), container, state);
  }

  container.replaceChildren();

  return BrowserHost.mount(App, Router.props(StoreRoute), container);
};

if (app !== null) {
  start(app).pipe(
    Layer.provide([
      BrowserRouter.layer({ routes: StoreRoute }),
      Catalogue.layerHttp.pipe(Layer.provide(FetchHttpClient.layer)),
      // Once for the whole store, so a build in this tab goes on from page to page.
      TabBuild.layerBrowser(() => new Sha256()),
    ]),
    Layer.launch,
    Effect.runFork,
  );
}
