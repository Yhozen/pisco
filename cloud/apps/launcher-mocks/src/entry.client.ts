// SPDX-License-Identifier: GPL-2.0-or-later
import { Effect, Layer } from "effect";
import { Router } from "effect/ui";
import { BrowserHost, BrowserRouter } from "effect/ui/html";
import { App } from "./App.ts";
import { MockRoute } from "./routes.ts";

const app = document.getElementById("app");

if (app !== null) {
  BrowserHost.mount(App, Router.props(MockRoute), app).pipe(
    Layer.provide(BrowserRouter.layer({ routes: MockRoute })),
    Layer.launch,
    Effect.runFork,
  );
}
