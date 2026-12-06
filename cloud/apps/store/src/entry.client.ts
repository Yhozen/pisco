// SPDX-License-Identifier: GPL-2.0-or-later
// The browser adopts the prerendered page: the same App, the route read from the address.
import { Effect, Layer, Schema } from "effect";
import { FetchHttpClient } from "effect/http";
import { Router } from "effect/ui";
import { BrowserRouter, HtmlHydrate } from "effect/ui/html";
import { App } from "./App.ts";
import { Catalogue } from "./catalogue/Catalogue.ts";
import { StoreRoute } from "./routes.ts";

const app = document.getElementById("app");

const state = Schema.decodeUnknownSync(Schema.fromJsonString(Schema.Record(Schema.String, Schema.Unknown)))(
  document.getElementById("state")?.textContent ?? "{}",
);

if (app !== null) {
  HtmlHydrate.hydrate(App, Router.props(StoreRoute), app, state).pipe(
    Layer.provide([
      BrowserRouter.layer({ routes: StoreRoute }),
      Catalogue.layerHttp.pipe(Layer.provide(FetchHttpClient.layer)),
    ]),
    Layer.launch,
    Effect.runFork,
  );
}
