// SPDX-License-Identifier: GPL-2.0-or-later
import type { Html } from "effect/ui/html";
import type { CatalogueApp } from "../catalogue/app.ts";
import { StoreRoute } from "../routes.ts";
import { KindBadge, LevelMeter, SystemDot } from "./marks.ts";
import { Poster } from "./Poster.ts";

export const AppCard = <M>(h: Html.H<M>, app: CatalogueApp) =>
  h.article
    .key(app.name)
    .class("app-card")
    .children(
      h.div.class("app-card__corner").children(KindBadge(h, app)),
      Poster(h, app),
      h.h3
        .class("app-card__title")
        .children(
          h.a.attr("href", StoreRoute.App.href({ params: { name: app.name } })).children(app.title),
          app.subtitle !== null && [" ", h.small(app.subtitle)],
        ),
      h.div
        .class("app-card__meta")
        .children(
          SystemDot(h, app),
          app.year !== null && h.span.class("t-small", "muted", "num").children(`${app.year}`),
          LevelMeter(h, app, "small"),
        ),
      h.p.class("app-card__blurb").children(app.blurb),
    );
