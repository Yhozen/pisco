// SPDX-License-Identifier: GPL-2.0-or-later
// The library: the games installed on this computer first, then what a click can get, in groups by what it takes.
import { Schema } from "effect";
import { AsyncResult } from "effect/reactivity";
import { Component, Head, UiSchema } from "effect/ui";
import { Html } from "effect/ui/html";
import { KINDS, kindOf } from "@pisco-cloud/store/catalogue/words";
import { LevelMeter, SystemDot } from "@pisco-cloud/store/components/marks";
import { Poster } from "@pisco-cloud/store/components/Poster";
import { moveOrPress, padSubscription } from "../pad/Pads.ts";
import { PadAction } from "../pad/pad.ts";
import { LauncherRoute } from "../routes.ts";
import { ReadShelf } from "../shelf/ReadShelf.ts";
import type { Game } from "../shelf/shelf.ts";
import { grouped } from "../shelf/shelf.ts";

export const LibraryMessage = UiSchema.TaggedEnum({
  PressedPad: { action: PadAction },
});

const Row = <M>(h: Html.H<M>, game: Game) => {
  const { app } = game;
  const here = game.installed !== null;

  return h.div
    .key(app.name)
    .class("lib-item")
    .children(
      Poster(h, app),
      h.div(
        h.div
          .class("lib-item__name")
          .children(
            h.a.attr("href", LauncherRoute.Game.href({ params: { name: app.name } })).children(app.title),
            app.subtitle !== null && h.small(` ${app.subtitle}`),
          ),
        h.div
          .class("lib-item__meta")
          .children(
            SystemDot(h, app),
            app.year !== null && h.span.class("num").children(`${app.year}`),
            !here && h.span(KINDS[kindOf(app)].label),
            LevelMeter(h, app, "small"),
          ),
      ),
      h.div.class("row").children(
        h.a
          .class("button", here ? "button--power" : "button--primary")
          .attrs({
            href: LauncherRoute.Game.href({ params: { name: app.name }, search: here ? { then: "play" } : {} }),
            "aria-label": here ? `Play ${app.title}` : `Get ${app.title}`,
          })
          .children(here ? "Play" : "Get"),
      ),
    );
};

export const LibraryNoDeps = Html.component({
  name: "Library",
  model: Schema.Struct({}),
  message: LibraryMessage,
  queries: { shelf: { query: ReadShelf, args: () => ({}) } },
}).make({
  init: () => ({}),
  update: {
    PressedPad: ($, { action }) => (action === "back" ? $ : $.run(moveOrPress(action))),
  },
  subscriptions: () => [padSubscription((action) => LibraryMessage.PressedPad({ action }))],
  head: () => [Head.title("Your games · PISCO Play")],
  view: (h) =>
    AsyncResult.match(h.queries.shelf, {
      onInitial: () => h.p.class("empty").children("Asking PISCO what you have…"),
      onFailure: () =>
        h.div
          .class("shelf-head")
          .attr("role", "alert")
          .children(
            h.h1.class("t-title").children("PISCO did not answer"),
            h.p("This page is PISCO’s own. Start it again with pisco launcher."),
          ),
      onSuccess: ({ value }) => {
        const groups = grouped(value);
        const installed = value.filter((game) => game.installed !== null).length;

        return h.div(
          h.header
            .class("shelf-head", "stack")
            .children(
              h.h1.class("t-title").children("Your games"),
              h.p
                .class("t-small", "muted")
                .children(
                  `${installed} installed, ${value.length - installed} more to get. They run here, from this computer.`,
                ),
            ),
          groups.length === 0 && h.p("The catalogue has no games yet."),
          groups.map((group) =>
            h.section
              .key(group.id)
              .class("shelf")
              .attr("aria-labelledby", `shelf-${group.id}`)
              .children(
                h.h2
                  .class("lib-group")
                  .children(
                    h.span.class("t-heading").attr("id", `shelf-${group.id}`).children(group.title),
                    h.span.class("t-small", "muted").children(group.what),
                  ),
                h.div.class("lib-list").children(group.games.map((game) => Row(h, game))),
              ),
          ),
        );
      },
    }),
});

export const Library = LibraryNoDeps.pipe(Component.provide(ReadShelf.layer));
