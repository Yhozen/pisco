// SPDX-License-Identifier: GPL-2.0-or-later
// The library, for a mouse (docs/design/launcher/, direction A "Shelf"): a game on this computer large on top, then
// rows of title cards, what is installed first and then by what a click takes. A pad's first press opens the
// controller mode (/tv): what fits a person who picked one up.
import { Schema } from "effect";
import { AsyncResult } from "effect/reactivity";
import { Command, Component, Head, Router, UiSchema } from "effect/ui";
import { Html } from "effect/ui/html";
import { GroupChip, Level, System } from "../components/marks.ts";
import { TitleCard } from "../components/TitleCard.ts";
import { padSubscription } from "../pad/Pads.ts";
import { PadAction } from "../pad/pad.ts";
import { LauncherRoute } from "../routes.ts";
import { ReadShelf } from "../shelf/ReadShelf.ts";
import type { Game, Shelf } from "../shelf/shelf.ts";
import { groupOf, rows } from "../shelf/shelf.ts";

type H = Html.H<LibraryMessage>;

export const LibraryMessage = UiSchema.TaggedEnum({
  PressedPad: { action: PadAction },
});

export type LibraryMessage = typeof LibraryMessage.Type;

const page = (game: Game) => LauncherRoute.Game.href({ params: { name: game.app.name } });
const play = (game: Game) => LauncherRoute.Game.href({ params: { name: game.app.name }, search: { then: "play" } });

const PlayIcon = (h: H) =>
  h.svg
    .class("size-4")
    .attrs({ viewBox: "0 0 16 16", fill: "currentColor", "aria-hidden": "true" })
    .children(h.path.attr("d", "M4 2.5v11l9.5-5.5z"));

// One game on this computer, large: the first of them.
const Hero = (h: H, game: Game) => {
  const { app } = game;

  return h.section
    .class("relative mt-8 h-[360px] animate-fade overflow-hidden rounded-3xl bg-night-2 ring-1 ring-white/5")
    .attr("aria-label", "On this computer")
    .children(
      h.div
        .class("absolute inset-y-0 right-0 w-[68%] [mask-image:linear-gradient(to_right,transparent,black_45%)]")
        .children(
          h.div
            .class("size-full animate-fade-slow")
            .children(TitleCard(h, app, { wide: true, bare: true, class: "size-full rounded-none" })),
        ),
      h.div.class("absolute inset-0 bg-linear-to-t from-night-2/70 to-transparent to-50%"),
      h.div.class("relative flex h-full max-w-xl flex-col justify-center gap-4 px-12").children(
        h.p.class("m-0 text-xs font-semibold tracking-[0.2em] text-power uppercase").children("On this computer"),
        h.p.class("m-0 text-6xl leading-none font-black tracking-tight").children(app.title),
        h.p.class("m-0 max-w-md leading-relaxed text-ink-2").children(app.blurb),
        h.div
          .class("flex items-center gap-3 text-sm text-ink-2")
          .children(
            Level(h, app),
            System(h, app),
            app.year !== null && [h.span.class("text-muted").children("·"), h.span.children(`${app.year}`)],
          ),
        h.div.class("mt-3 flex gap-3").children(
          h.a
            .class(
              "inline-flex items-center gap-2.5 rounded-full bg-power px-7 py-3.5 font-semibold text-white no-underline shadow-[0_10px_30px_-10px] shadow-power",
              "transition-[scale,background-color] duration-200 ease-spring hover:scale-[1.03] hover:bg-power-2 active:scale-[0.97]",
              "focus-visible:outline-2 focus-visible:outline-offset-2 focus-visible:outline-white",
            )
            .attrs({ href: play(game), "aria-label": `Play ${app.title}` })
            .children(PlayIcon(h), "Play"),
          h.a
            .class(
              "rounded-full px-6 py-3.5 font-semibold text-ink-2 no-underline ring-1 ring-white/15 transition-colors hover:bg-white/5 hover:text-ink",
            )
            .attrs({ href: page(game), "aria-label": `${app.title}: its page` })
            .children("Its page"),
        ),
      ),
    );
};

const Card = (h: H, game: Game) => {
  const { app } = game;
  const group = groupOf(game);

  return h.a
    .key(app.name)
    .class("group w-44 shrink-0 snap-start text-left text-ink no-underline outline-none")
    .attrs({
      href: page(game),
      "aria-label": group === "installed" || group === "elsewhere" ? app.title : `Get ${app.title}`,
    })
    .children(
      h.div
        .class(
          "relative rounded-[10px] transition-[translate,box-shadow] duration-500 ease-out-expo",
          "group-hover:-translate-y-1.5 group-hover:shadow-[0_24px_48px_-16px_rgb(0_0_0/0.8)]",
          "group-focus-visible:-translate-y-1.5 group-focus-visible:ring-2 group-focus-visible:ring-white group-focus-visible:ring-offset-4 group-focus-visible:ring-offset-night",
        )
        .children(
          TitleCard(h, app),
          group !== null &&
            group !== "installed" &&
            h.div.class("absolute top-2.5 left-2.5").children(GroupChip(h, group)),
        ),
      h.div.class("mt-3 truncate font-semibold").children(app.title),
      h.div.class("truncate text-sm text-muted").children(app.subtitle ?? app.maker),
      h.div.class("mt-1 text-sm text-ink-2").children(System(h, app)),
    );
};

const Row = (h: H, id: string, title: string, what: string, games: Shelf, delay: number) =>
  h.section
    .key(id)
    .class("mt-12 animate-rise")
    .style({ animationDelay: `${delay}ms` })
    .attr("aria-labelledby", `row-${id}`)
    .children(
      h.div
        .class("mb-5 flex items-baseline gap-3")
        .children(
          h.h2.class("m-0 text-2xl font-extrabold tracking-tight").attr("id", `row-${id}`).children(title),
          h.span.class("text-sm text-muted").children(what),
        ),
      h.div
        .class("no-bar -mx-10 flex snap-x scroll-px-10 gap-6 overflow-x-auto px-10 pt-2 pb-6")
        .children(games.map((game) => Card(h, game))),
    );

export const LibraryNoDeps = Html.component({
  name: "Library",
  model: Schema.Struct({}),
  message: LibraryMessage,
  queries: { shelf: { query: ReadShelf, args: () => ({}) } },
}).make({
  init: () => ({}),
  update: {
    PressedPad: ($) => $.run(Router.push(LauncherRoute, LauncherRoute.Tv({})).pipe(Command.asNoop)),
  },
  subscriptions: () => [padSubscription((action) => LibraryMessage.PressedPad({ action }))],
  head: () => [Head.title("Your games · PISCO Play")],
  view: (h) =>
    AsyncResult.match(h.queries.shelf, {
      onInitial: () => h.p.class("py-16 text-muted").children("Asking PISCO what you have…"),
      onFailure: () =>
        h.div
          .class("py-16")
          .attr("role", "alert")
          .children(
            h.h1.class("m-0 text-4xl font-black tracking-tight").children("PISCO did not answer"),
            h.p.class("text-ink-2").children("This page is PISCO’s own. Start it again with pisco launcher."),
          ),
      onSuccess: ({ value }) => {
        const installed = value.filter((game) => game.installed !== null);
        const more = value.filter((game) => game.installed === null && game.elsewhere !== true);
        const hero = installed[0] ?? null;

        return h.div.class("pb-16").children(
          h.header
            .class("flex items-baseline gap-4 pt-10")
            .children(
              h.h1.class("m-0 text-4xl font-black tracking-tight").children("Your games"),
              h.p
                .class("m-0 text-sm text-muted")
                .children(
                  `${installed.length} installed, ${more.length} more to get. They run here, from this computer.`,
                ),
            ),
          value.length === 0 && h.p.class("text-ink-2").children("The catalogue has no games yet."),
          hero !== null && Hero(h, hero),
          installed.length > 1 &&
            Row(h, "installed", "Installed", "On this computer. They start at once.", installed, 80),
          rows(value).map((row, i) => Row(h, row.id, row.title, row.what, row.games, 160 + i * 80)),
        );
      },
    }),
});

export const Library = LibraryNoDeps.pipe(Component.provide(ReadShelf.layer));
