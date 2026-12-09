// SPDX-License-Identifier: GPL-2.0-or-later
// Every page is made at build time (vite build prerenders these paths); there is no server of ours behind them.
import { Effect, Layer } from "effect";
import { layerHttp } from "effect/ui/html/HtmlServerHttp";
import { document } from "virtual:effect/ui/document";
import { TabBuild } from "@pisco-cloud/local/TabBuild";
import { App } from "./App.ts";
import { Catalogue } from "./catalogue/Catalogue.ts";
import { layerNode } from "./catalogue/server.ts";
import { StoreRoute } from "./routes.ts";

// A page made at build time has no browser behind it: nothing is built in a tab there.
export default layerHttp(App, { routes: StoreRoute, document }).pipe(Layer.provide([layerNode, TabBuild.layerAbsent]));

// One page per app of the catalogue. A catalogue that cannot be read fails here, and the build with it.
export const prerender = Effect.gen(function* () {
  const catalogue = yield* Catalogue;
  const apps = yield* catalogue.apps;

  return [
    StoreRoute.Home.href(),
    StoreRoute.Apps.href(),
    ...apps.map(({ name }) => StoreRoute.App.href({ params: { name } })),
    StoreRoute.Check.href(),
    StoreRoute.Get.href(),
    // On a person's computer, PISCO serves these with what it has; on the web they say where the library is.
    StoreRoute.Library.href(),
    StoreRoute.Build.href(),
    // 404.html, for every address with no file. An app added to the catalogue after this build is at one of them: the
    // browser reads the address and the site's catalogue, and shows its page.
    "/404",
  ];
}).pipe(Effect.provide(layerNode));
