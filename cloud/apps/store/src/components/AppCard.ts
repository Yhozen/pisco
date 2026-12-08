// SPDX-License-Identifier: GPL-2.0-or-later
// AppCard: a picture, the name (the whole card is its link), where it runs and how far it is checked.
import type { Html } from "effect/ui/html";
import type { CatalogueApp } from "../catalogue/app.ts";
import { StoreRoute } from "../routes.ts";
import { num } from "../ui/style.ts";
import { KindBadge, LevelMeter, SystemDot } from "./marks.ts";
import { Poster } from "./Poster.ts";

export const AppCard = <M>(h: Html.H<M>, app: CatalogueApp) =>
  h.article
    .key(app.name)
    .class("group relative grid content-start gap-3")
    .children(
      h.div.class("absolute top-[0.6rem] left-[0.6rem] z-1").children(KindBadge(h, app, "picture")),
      Poster(h, app, {
        class:
          "shadow-1 transition-[transform,box-shadow] duration-(--t-base) ease-out group-hover:-translate-y-0.5 group-hover:shadow-2 group-active:scale-[0.985] [&_img]:transition-transform [&_img]:duration-700 [&_img]:ease-out motion-safe:group-hover:[&_img]:scale-[1.03]",
      }),
      h.h3.class("font-serif text-[1.05rem] leading-[1.25] font-semibold tracking-[-0.01em]").children(
        // The whole card is the link
        h.a
          .class("no-underline after:absolute after:inset-0")
          .attr("href", StoreRoute.App.href({ params: { name: app.name } }))
          .children(app.title),
        app.subtitle !== null && [
          " ",
          h.small
            .class("font-sans text-sm leading-[1.3] font-normal tracking-normal text-muted")
            .children(app.subtitle),
        ],
      ),
      h.div
        .class("flex flex-wrap items-center gap-x-3 gap-y-2")
        .children(
          SystemDot(h, app),
          app.year !== null && h.span.class("text-sm text-muted", num).children(`${app.year}`),
          LevelMeter(h, app, "small"),
        ),
      h.p.class("text-sm text-ink-2").children(app.blurb),
    );
