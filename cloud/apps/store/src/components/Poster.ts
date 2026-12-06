// SPDX-License-Identifier: GPL-2.0-or-later
// Poster: a frame of our own run when the catalogue has one, or a title card set in type. The catalogue has a picture
// only for apps built from our own sources, so nothing of someone else's game can come through here.
import type { Html } from "effect/ui/html";
import type { CatalogueApp } from "../catalogue/app.ts";
import { systemOf } from "../catalogue/words.ts";

export const Poster = <M>(h: Html.H<M>, app: CatalogueApp) => {
  const system = systemOf(app);
  const picture = app.media?.poster ?? null;

  // A program's poster is its output as text (poster.txt): its title card stands in until the store draws those.
  if (picture?.endsWith(".png") === true) {
    return h.div
      .class("poster")
      .attr("data-system", system.id)
      .children(
        h.img.attrs({
          src: picture,
          alt: `${app.title}, running in PISCO`,
          width: "640",
          height: "400",
          loading: "lazy",
          decoding: "async",
        }),
      );
  }

  return h.div
    .class("poster", "poster--title")
    .attrs({ "data-system": system.id, "aria-hidden": "true" })
    .children(
      h.span.class("poster__year").children(app.year === null ? "" : `${app.year}`),
      h.span.class("poster__name").children(app.title, app.subtitle !== null && h.small(app.subtitle)),
      h.span.class("poster__system").attr("data-system", system.id).children(system.label),
    );
};
