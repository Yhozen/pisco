// SPDX-License-Identifier: GPL-2.0-or-later
// The launcher in a browser: drawn here, from what PISCO on this computer says (its data is local: nothing is made at
// build time).
import { Effect, Layer } from "effect";
import { FetchHttpClient } from "effect/http";
import { Router } from "effect/ui";
import { BrowserHost, BrowserRouter } from "effect/ui/html";
import { Local } from "@pisco-cloud/local/Local";
import { App } from "./App.ts";
import { Pads } from "./pad/Pads.ts";
import { LauncherRoute } from "./routes.ts";

const app = document.getElementById("app");

if (app !== null) {
  BrowserHost.mount(App, Router.props(LauncherRoute), app).pipe(
    Layer.provide([
      BrowserRouter.layer({ routes: LauncherRoute, base: "/launcher" }),
      Local.layerHttp().pipe(Layer.provide(FetchHttpClient.layer)),
      Pads.layerBrowser,
    ]),
    Layer.launch,
    Effect.runFork,
  );
}
