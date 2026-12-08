// SPDX-License-Identifier: GPL-2.0-or-later
// The controller mode (docs/design/launcher/, direction B "Couch"), at /tv: one row of games, installed first, and a
// focus that glides along it; the focused game's colours fill the screen; the buttons are named at the bottom.
// A plays (the game's page in this mode, `then=play`: it asks first if it must), Y opens its page, the menu leads back
// to the library for a mouse. The keyboard stands in for a pad: arrows, Enter, Y, M.
import logo from "../../../../../docs/img/pisco.png";
import { Schema } from "effect";
import { AsyncResult } from "effect/reactivity";
import { Command, Component, Head, Router, UiSchema } from "effect/ui";
import { Html, HtmlSubscription } from "effect/ui/html";
import { Drawer, ListNavigation } from "effect/ui/kit";
import { Dot, GROUP_DOT, Hint, Level, System } from "../components/marks.ts";
import { TitleCard } from "../components/TitleCard.ts";
import { padSubscription } from "../pad/Pads.ts";
import type { PadAction } from "../pad/pad.ts";
import { LauncherRoute } from "../routes.ts";
import { ReadShelf } from "../shelf/ReadShelf.ts";
import type { Game, Shelf } from "../shelf/shelf.ts";
import { GROUPS, groupOf, inOrder } from "../shelf/shelf.ts";

const CARD = 168;
const GAP = 22;
const DIVIDER = 64;

export const CouchMessage = UiSchema.TaggedEnum({
  PressedKey: { key: Schema.String },
  FocusedCard: { index: Schema.Number },
  RequestedCloseMenu: {},
});

export type CouchMessage = typeof CouchMessage.Type;

type H = Html.H<CouchMessage>;

// What a pad's button is, as a key: the page answers both the same way.
const PAD_KEYS: Record<PadAction, string> = {
  left: "ArrowLeft",
  right: "ArrowRight",
  up: "ArrowUp",
  down: "ArrowDown",
  press: "Enter",
  back: "Escape",
  details: "y",
  menu: "m",
};

// The games a click can get, in the row's order: the ones nothing can get (built only from source) are left out.
const rowOf = (shelf: Shelf): Shelf => inOrder(shelf).filter((game) => groupOf(game) !== null);

const installedCount = (row: Shelf) => row.filter((game) => game.installed !== null).length;

const offset = (row: Shelf, i: number) => {
  const here = installedCount(row);

  return i * (CARD + GAP) + (here > 0 && i >= here ? DIVIDER : 0);
};

const what = (game: Game) => {
  const group = groupOf(game);

  return GROUPS.find((g) => g.id === group)?.title ?? "";
};

const Backdrop = (h: H, game: Game, fresh: boolean) =>
  h.div
    .key(`backdrop-${game.app.name}`)
    .class("absolute inset-0", fresh && "animate-fade-slow")
    .children(
      h.div
        .class("absolute inset-y-0 right-0 w-[78%] [mask-image:linear-gradient(to_right,transparent,black_40%)]")
        .children(TitleCard(h, game.app, { wide: true, bare: true, class: "size-full rounded-none" })),
      h.div.class("absolute inset-0 bg-linear-to-t from-night via-night/60 via-40% to-transparent"),
      h.div.class("absolute inset-x-0 top-0 h-24 bg-linear-to-b from-night/70 to-transparent"),
    );

const Hero = (h: H, game: Game) => {
  const { app } = game;
  const group = groupOf(game);

  return h.div
    .key(`hero-${app.name}`)
    .class("absolute top-24 left-14 grid max-w-xl animate-rise gap-4")
    .children(
      h.div
        .class("flex items-center gap-2 text-sm font-semibold text-ink-2")
        .children(group !== null && Dot(h, GROUP_DOT[group]), what(game)),
      h.h1
        .class(
          "m-0 text-[64px] leading-[0.95] font-black tracking-[-0.03em] text-balance [text-shadow:0_4px_30px_rgb(0_0_0/0.6)]",
        )
        .children(app.title),
      h.div
        .class("flex items-center gap-3 text-[15px] text-ink-2")
        .children(
          app.year !== null && [
            h.span.class("font-mono").children(`${app.year}`),
            h.span.class("text-muted").children("·"),
          ],
          System(h, app),
          h.span.class("text-muted").children("·"),
          Level(h, app, "large"),
        ),
      h.p.class("m-0 max-w-md text-[17px] leading-relaxed text-ink-2").children(app.blurb),
    );
};

const Card = (h: H, row: Shelf, game: Game, i: number, focus: number) => {
  const on = i === focus;
  const group = groupOf(game);

  return h.button
    .key(game.app.name)
    .class(
      "absolute bottom-0 origin-bottom outline-none transition-[scale,opacity,filter] duration-500 ease-out-expo",
      on ? "z-10 scale-[1.14]" : "opacity-70 saturate-[0.85] hover:opacity-100",
    )
    .style({ left: `${offset(row, i)}px`, width: `${CARD}px` })
    .attrs({
      type: "button",
      tabindex: on ? "0" : "-1",
      "aria-label": `${game.app.title}: ${what(game)}`,
      "aria-current": on ? "true" : undefined,
    })
    .on("click", on ? CouchMessage.PressedKey({ key: "Enter" }) : CouchMessage.FocusedCard({ index: i }))
    .children(
      h.div
        .class(
          "relative rounded-[10px] transition-shadow duration-500 ease-out-expo",
          on && "shadow-[0_0_0_3px_white,0_20px_60px_-10px_rgb(0_0_0/0.9),0_0_40px_-6px_rgb(255_255_255/0.35)]",
        )
        .children(
          TitleCard(h, game.app),
          group !== null &&
            group !== "installed" &&
            h.span
              .class("absolute top-2 right-2 grid size-6 place-items-center rounded-full bg-black/60 backdrop-blur-md")
              .children(Dot(h, GROUP_DOT[group])),
        ),
    );
};

const Menu = (h: H, open: boolean) =>
  Drawer(h, {
    props: { open, swipeDirection: "left" },
    onEmit: {
      RequestedOpen: () => undefined,
      RequestedClose: () => CouchMessage.RequestedCloseMenu(),
      Settled: () => undefined,
      Snapped: () => undefined,
    },
    view: (drawer) =>
      h.div
        .class("contents")
        .children(
          drawer
            .portal(h.div)
            ?.children(
              drawer.backdrop(
                h.div.class(
                  "fixed inset-0 z-40 bg-black/50 transition-opacity duration-500 ease-out-expo data-ending-style:opacity-0 data-starting-style:opacity-0",
                ),
              ),
              drawer
                .viewport(h.div.class("fixed inset-y-0 left-0 z-40 flex"))
                .children(
                  drawer
                    .popup(
                      h.div.class(
                        "flex h-full w-80 flex-col gap-1 bg-night-2/95 p-6 pt-8 shadow-2xl ring-1 ring-white/5 outline-none backdrop-blur-xl",
                        "transition-transform duration-500 ease-out-expo data-ending-style:-translate-x-full data-starting-style:-translate-x-full",
                      ),
                    )
                    .children(
                      drawer
                        .title(h.h2.class("mt-0 mb-6 flex items-center gap-3 text-lg font-bold"))
                        .children(h.img.class("size-7").attrs({ src: logo, alt: "" }), "PISCO Play"),
                      drawer
                        .close(
                          h.button.class(
                            "rounded-xl bg-white/8 px-4 py-3 text-left text-lg font-semibold text-ink outline-none focus-visible:bg-white focus-visible:text-night",
                          ),
                        )
                        .children("Your games"),
                      h.a
                        .class(
                          "rounded-xl px-4 py-3 text-lg font-semibold text-ink-2 no-underline outline-none hover:bg-white/8 hover:text-ink focus-visible:bg-white focus-visible:text-night",
                        )
                        .attr("href", LauncherRoute.Library.href())
                        .children("The library, for a mouse"),
                    ),
                ),
            ),
        ),
  });

export const CouchNoDeps = Html.component({
  name: "Couch",
  model: Schema.Struct({
    focus: Schema.Number,
    // the game focused before, whose colours fade out under the new one's
    was: Schema.Number,
    menu: Schema.Boolean,
  }),
  message: CouchMessage,
  queries: { shelf: { query: ReadShelf, args: () => ({}) } },
}).make({
  init: () => ({ focus: 0, was: 0, menu: false }),
  update: ($, message) => {
    const row = AsyncResult.isSuccess($.queries.shelf) ? rowOf($.queries.shelf.value) : [];
    const game = row[$.model.focus] ?? null;

    const go = (search: { readonly then?: "play" }) =>
      game === null
        ? $
        : $.run(
            Router.push(
              LauncherRoute,
              LauncherRoute.Game({ params: { name: game.app.name }, search: { ...search, mode: "tv" } }),
            ).pipe(Command.asNoop),
          );

    return CouchMessage.match(message, {
      FocusedCard: ({ index }) => $.evolve({ focus: index, was: $.model.focus }),
      RequestedCloseMenu: () => $.evolve({ menu: false }),
      PressedKey: ({ key }) => {
        if (key === "m") {
          return $.evolve({ menu: !$.model.menu });
        }

        if ($.model.menu) {
          return key === "Escape" ? $.evolve({ menu: false }) : $;
        }

        if (key === "Enter") {
          return go({ then: "play" });
        }

        if (key === "y") {
          return go({});
        }

        const next = ListNavigation.target(key, {
          at: $.model.focus,
          last: row.length - 1,
          orientation: "horizontal",
          loop: "none",
        });

        return next === undefined || next === $.model.focus ? $ : $.evolve({ focus: next, was: $.model.focus });
      },
    });
  },
  subscriptions: ({ model }) => [
    padSubscription((action) => CouchMessage.PressedKey({ key: PAD_KEYS[action] })),
    HtmlSubscription.keySequences(
      [
        ...(model.menu ? [] : ["ArrowLeft", "ArrowRight", "Home", "End", "Enter", "y"]),
        "m",
        ...(model.menu ? ["Escape"] : []),
      ].map((key) => ({ key, message: CouchMessage.PressedKey({ key }) })),
    ),
  ],
  head: () => [Head.title("PISCO Play")],
  view: (h, model) =>
    AsyncResult.match(h.queries.shelf, {
      onInitial: () => h.p.class("grid h-dvh place-items-center text-muted").children("Asking PISCO what you have…"),
      onFailure: () =>
        h.div
          .class("grid h-dvh content-center gap-3 px-14")
          .attr("role", "alert")
          .children(
            h.h1.class("m-0 text-5xl font-black tracking-tight").children("PISCO did not answer"),
            h.p.class("m-0 text-ink-2").children("This page is PISCO’s own. Start it again with pisco launcher."),
          ),
      onSuccess: ({ value }) => {
        const row = rowOf(value);
        const game = row[model.focus] ?? null;
        const was = row[model.was] ?? null;
        const here = installedCount(row);

        if (game === null) {
          return h.div
            .class("grid h-dvh content-center gap-3 px-14")
            .children(h.h1.class("m-0 text-5xl font-black tracking-tight").children("No games yet"));
        }

        const shift = Math.max(0, offset(row, model.focus) - offset(row, Math.min(model.focus, 1)));

        return h.div.class("relative h-dvh overflow-hidden bg-night select-none").children(
          was !== null && model.was !== model.focus && Backdrop(h, was, false),
          Backdrop(h, game, model.was !== model.focus),
          h.header
            .class("absolute inset-x-0 top-0 flex h-14 items-center gap-3 px-8 text-sm font-semibold text-ink-2")
            .children(
              h.img.class("size-6").attrs({ src: logo, alt: "" }),
              h.span.class("text-ink").children("PISCO Play"),
            ),
          Hero(h, game),
          h.div
            .class("absolute right-0 bottom-24 left-14 h-[300px]")
            .attrs({ role: "group", "aria-label": "Your games" })
            .children(
              h.div
                .class("absolute inset-0 transition-transform duration-[600ms] ease-out-expo")
                .style({ transform: `translateX(${-shift}px)` })
                .children(
                  row.map((g, i) => Card(h, row, g, i, model.focus)),
                  here > 0 &&
                    here < row.length &&
                    h.div
                      .class(
                        "absolute bottom-0 flex h-[252px] rotate-180 items-end pb-2 text-[11px] font-bold tracking-[0.25em] text-muted uppercase [writing-mode:vertical-rl]",
                      )
                      .style({ left: `${offset(row, here) - DIVIDER + 6}px` })
                      .attr("aria-hidden", "true")
                      .children("Get more"),
                ),
            ),
          h.footer
            .class(
              "absolute inset-x-0 bottom-0 flex h-14 items-center gap-6 bg-black/45 px-8 text-sm font-semibold text-ink-2 backdrop-blur-xl",
            )
            .children(
              h.span.class("flex-1"),
              Hint(h, "menu", "Menu"),
              Hint(h, "Y", "Its page"),
              h.span.class("text-ink").children(Hint(h, "A", game.installed !== null ? "Play" : "Get and play")),
            ),
          Menu(h, model.menu),
        );
      },
    }),
});

export const Couch = CouchNoDeps.pipe(Component.provide(ReadShelf.layer));
