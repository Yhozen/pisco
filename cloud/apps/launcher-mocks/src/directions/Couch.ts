// SPDX-License-Identifier: GPL-2.0-or-later
// Direction B, "Couch", after SteamOS's gaming mode: a controller from the sofa. One row of games and a focus that
// glides along it; the focused game's colours fill the screen; the buttons are named at the bottom. The keys stand in
// for a pad: arrows, Enter or A, Esc or B, Y for details, M for the menu.
import logo from "../../../../../docs/img/pisco.png";
import { Schema } from "effect";
import { UiSchema } from "effect/ui";
import { Html, HtmlSubscription } from "effect/ui/html";
import { Drawer, ListNavigation } from "effect/ui/kit";
import { about, byName, gameAt, GAMES, installed, LEVELS, STATES } from "../games.ts";
import type { Game } from "../games.ts";
import { BuildSteps, ConsentDialog, Devices, Dot, Glyph, LevelBar, Player } from "../parts.ts";
import { clock, nameOf, press, Show, Sim, simFrom, tick, yes } from "../play.ts";
import { TitleCard } from "../TitleCard.ts";

type H<M> = Html.H<M>;

// Installed first, then what a click can get
const ROW: ReadonlyArray<Game> = [...installed, ...GAMES.filter((g) => g.state !== "installed")];
const CARD = 168;
const GAP = 22;
const DIVIDER = 64;
const offset = (i: number) => i * (CARD + GAP) + (i >= installed.length ? DIVIDER : 0);

const MENU = ["Library", "Get more", "Downloads", "Settings", "Quit PISCO Play"] as const;

export const CouchMessage = UiSchema.TaggedEnum({
  PressedArrow: { key: Schema.String },
  PressedA: {},
  PressedB: {},
  PressedY: {},
  PressedMenu: {},
  FocusedCard: { index: Schema.Number },
  RequestedCloseMenu: {},
  RequestedCloseDetails: {},
  AnsweredYes: {},
  AnsweredNo: {},
  Ticked: {},
});

type Msg = typeof CouchMessage.Type;

const Backdrop = (h: H<Msg>, g: Game, fresh: boolean) =>
  h.div
    .key(`backdrop-${g.name}`)
    .class("absolute inset-0", fresh && "animate-[fade_900ms_var(--ease-out-expo)_both]")
    .children(
      h.div
        .class("absolute inset-y-0 right-0 w-[78%] [mask-image:linear-gradient(to_right,transparent,black_40%)]")
        .children(TitleCard(h, g, { wide: true, bare: true, class: "size-full rounded-none" })),
      h.div.class("absolute inset-0 bg-linear-to-t from-night via-night/60 via-40% to-transparent"),
      h.div.class("absolute inset-x-0 top-0 h-24 bg-linear-to-b from-night/70 to-transparent"),
    );

const Hero = (h: H<Msg>, g: Game, sim: Sim) => {
  const mine = nameOf(sim) === g.name;

  return h.div
    .key(`hero-${g.name}`)
    .class("absolute top-28 left-14 grid max-w-xl animate-rise gap-4")
    .children(
      h.div
        .class("flex items-center gap-2 text-sm font-semibold text-ink-2")
        .children(
          Dot(h, STATES[g.state].dot),
          g.state === "installed" ? (g.played ?? "Installed") : STATES[g.state].label,
        ),
      h.h1
        .class(
          "m-0 text-[64px] leading-[0.95] font-black tracking-[-0.03em] text-balance [text-shadow:0_4px_30px_rgb(0_0_0/0.6)]",
        )
        .children(g.title),
      h.div
        .class("flex items-center gap-3 text-[15px] text-ink-2")
        .children(
          h.span.class("font-mono").children(`${g.year}`),
          h.span.class("text-muted").children("·"),
          g.system,
          h.span.class("text-muted").children("·"),
          LevelBar(h, g.level, "md"),
          LEVELS[g.level].label,
        ),
      mine && Sim.is("Building")(sim)
        ? h.div
            .class("mt-2 w-[440px] animate-fade rounded-2xl bg-black/50 p-5 backdrop-blur-xl")
            .children(BuildSteps(h, g, sim.progress, { compact: true }))
        : h.p.class("m-0 max-w-md text-[17px] leading-relaxed text-ink-2").children(g.blurb),
    );
};

const Card = (h: H<Msg>, g: Game, i: number, focus: number, sim: Sim, launching: boolean) => {
  const on = i === focus;
  const building = Sim.is("Building")(sim) && sim.name === g.name ? sim.progress : null;

  return h.button
    .key(g.name)
    .class(
      "absolute bottom-0 origin-bottom outline-none transition-[scale,opacity,filter] duration-500 ease-out-expo",
      on ? "z-10 scale-[1.14]" : "opacity-70 saturate-[0.85] hover:opacity-100",
    )
    .style({ left: `${offset(i)}px`, width: `${CARD}px` })
    .attrs({
      tabindex: on ? "0" : "-1",
      "aria-label": `${g.title}: ${STATES[g.state].label}`,
      "aria-current": on ? "true" : undefined,
    })
    .on("click", on ? CouchMessage.PressedA() : CouchMessage.FocusedCard({ index: i }))
    .children(
      h.div
        .class(
          "relative rounded-[10px] transition-shadow duration-500 ease-out-expo",
          on && "shadow-[0_0_0_3px_white,0_20px_60px_-10px_rgb(0_0_0/0.9),0_0_40px_-6px_rgb(255_255_255/0.35)]",
        )
        .children(
          TitleCard(h, g, { vt: on && launching ? "launch" : undefined }),
          g.state !== "installed" &&
            h.span
              .class("absolute top-2 right-2 grid size-6 place-items-center rounded-full bg-black/60 backdrop-blur-md")
              .children(Dot(h, STATES[g.state].dot)),
          building !== null &&
            h.div
              .class("contents")
              .children(
                h.span
                  .class(
                    "absolute top-2.5 left-2.5 rounded-full bg-black/60 px-2 py-0.5 font-mono text-[11px] text-ink backdrop-blur-md",
                  )
                  .children(`${Math.round(building * 100)}%`),
                h.div
                  .class("absolute inset-x-2.5 bottom-2.5 h-1 overflow-hidden rounded-full bg-black/50")
                  .children(
                    h.div
                      .class("h-full rounded-full bg-power transition-[width] duration-200")
                      .style({ width: `${building * 100}%` }),
                  ),
              ),
        ),
    );
};

const Hints = (h: H<Msg>, g: Game, sim: Sim) =>
  h.footer
    .class(
      "absolute inset-x-0 bottom-0 flex h-14 items-center gap-6 bg-black/45 px-8 text-sm font-semibold text-ink-2 backdrop-blur-xl",
    )
    .children(
      h.img.class("size-5 opacity-80").attrs({ src: logo, alt: "" }),
      h.span
        .class("text-muted")
        .children(
          Sim.is("Building")(sim) ? `Building ${byName(sim.name).title} · you can go on looking` : "PISCO Play",
        ),
      h.span.class("flex-1"),
      h.span.class("flex items-center gap-2").children(Glyph(h, "menu"), "Menu"),
      h.span.class("flex items-center gap-2").children(Glyph(h, "Y"), "Details"),
      h.span.class("flex items-center gap-2 text-ink").children(Glyph(h, "A"), STATES[g.state].act),
    );

export const Couch = Html.component({
  name: "Couch",
  props: Schema.Struct({
    game: Schema.UndefinedOr(Schema.String),
    show: Schema.UndefinedOr(Show),
    p: Schema.UndefinedOr(Schema.String),
  }),
  model: Schema.Struct({
    focus: Schema.Number,
    // the game focused before, whose colours fade out under the new one's
    was: Schema.Number,
    menu: Schema.Boolean,
    details: Schema.Boolean,
    sim: Sim,
    launching: Schema.Boolean,
    frozen: Schema.Boolean,
  }),
  message: CouchMessage,
}).make({
  init: ($) => {
    const at = Math.max(
      0,
      ROW.findIndex((g) => g.name === $.props.game),
    );

    return {
      focus: at,
      was: at,
      menu: $.props.show === "menu",
      details: $.props.show === "detail",
      sim: simFrom($.props.game, $.props.show, $.props.p),
      launching: false,
      frozen: $.props.show === "building",
    };
  },
  update: {
    PressedArrow: ($, { key }) => {
      const next = ListNavigation.target(key, {
        at: $.model.focus,
        last: ROW.length - 1,
        orientation: "horizontal",
        loop: "none",
      });

      return next === undefined || next === $.model.focus ? $.model : $.evolve({ focus: next, was: $.model.focus });
    },
    FocusedCard: ($, { index }) => $.evolve({ focus: index, was: $.model.focus }),
    PressedA: ($) => {
      const g = gameAt(ROW, $.model.focus);

      if (Sim.is("Consent")($.model.sim)) {
        return $.evolve({ sim: yes($.model.sim) });
      }

      if (!Sim.is("Idle")($.model.sim)) {
        return $.model;
      }

      return g.state === "installed"
        ? $.evolve({ sim: press(g.name), launching: true, details: false }).viewTransition(["launch"])
        : $.evolve({ sim: press(g.name), details: false });
    },
    PressedB: ($) =>
      Sim.is("Running")($.model.sim) || Sim.is("Consent")($.model.sim)
        ? $.evolve({ sim: Sim.Idle(), launching: false })
        : $.evolve({ details: false, menu: false }),
    PressedY: ($) => $.evolve({ details: (d) => !d }),
    PressedMenu: ($) => $.evolve({ menu: (m) => !m }),
    RequestedCloseMenu: ($) => $.evolve({ menu: false }),
    RequestedCloseDetails: ($) => $.evolve({ details: false }),
    AnsweredYes: ($) => $.evolve({ sim: yes($.model.sim) }),
    AnsweredNo: ($) => $.evolve({ sim: Sim.Idle() }),
    Ticked: ($) => {
      const sim = tick($.model.sim);

      return $.evolve({
        sim,
        launching: Sim.is("Starting")(sim) || Sim.is("Running")(sim) ? $.model.launching : false,
      });
    },
  },
  subscriptions: ({ model }) => {
    const overlay = model.menu || model.details;
    const playing = Sim.is("Running")(model.sim) || Sim.is("Starting")(model.sim);

    return [
      ...clock(model.sim, model.frozen, CouchMessage.Ticked()),
      HtmlSubscription.keySequences(
        playing
          ? [{ key: "Escape", message: CouchMessage.PressedB() }]
          : Sim.is("Consent")(model.sim)
            ? [
                { key: "Enter", message: CouchMessage.PressedA() },
                { key: "a", message: CouchMessage.PressedA() },
                { key: "b", message: CouchMessage.PressedB() },
              ]
            : [
                ...(overlay
                  ? []
                  : ["ArrowLeft", "ArrowRight", "Home", "End"].map((key) => ({
                      key,
                      message: CouchMessage.PressedArrow({ key }),
                    }))),
                ...(overlay
                  ? []
                  : [
                      { key: "Enter", message: CouchMessage.PressedA() },
                      { key: "a", message: CouchMessage.PressedA() },
                    ]),
                { key: "b", message: CouchMessage.PressedB() },
                { key: "y", message: CouchMessage.PressedY() },
                { key: "m", message: CouchMessage.PressedMenu() },
              ],
      ),
    ];
  },
  view: (h, model) => {
    const g = gameAt(ROW, model.focus);
    const was = gameAt(ROW, model.was);
    const playing = Sim.is("Running")(model.sim) ? byName(model.sim.name) : null;

    return h.div.class("relative h-dvh overflow-hidden bg-night select-none").children(
      model.was !== model.focus && Backdrop(h, was, false),
      Backdrop(h, g, model.was !== model.focus),
      h.header
        .class("absolute inset-x-0 top-0 flex h-14 items-center gap-3 px-8 text-sm font-semibold text-ink-2")
        .children(
          h.span.class("flex-1"),
          h.span.class("flex items-center gap-2").children(
            h.svg
              .class("size-5")
              .attrs({
                viewBox: "0 0 24 24",
                fill: "none",
                stroke: "currentColor",
                "stroke-width": "1.6",
                "aria-hidden": "true",
              })
              .children(
                h.path.attr(
                  "d",
                  "M7 9h3M8.5 7.5v3M15 9h.01M17 11h.01M6.5 5h11a4 4 0 0 1 4 4.5l-.8 6a3 3 0 0 1-5.2 1.6L14 15h-4l-1.5 2.1a3 3 0 0 1-5.2-1.6l-.8-6A4 4 0 0 1 6.5 5z",
                ),
              ),
            "Controller",
          ),
          h.span.class("font-mono text-ink").children("21:40"),
        ),
      Hero(h, g, model.sim),
      h.div.class("absolute right-0 bottom-24 left-14 h-[300px]").children(
        h.div
          .class("absolute inset-0 transition-transform duration-[600ms] ease-out-expo")
          .style({ transform: `translateX(${-Math.max(0, offset(model.focus) - offset(Math.min(model.focus, 1)))}px)` })
          .children(
            ROW.map((card, i) => Card(h, card, i, model.focus, model.sim, model.launching)),
            h.div
              .class(
                "absolute bottom-0 flex h-[252px] items-end pb-2 text-[11px] font-bold tracking-[0.25em] text-muted uppercase [writing-mode:vertical-rl] rotate-180",
              )
              .style({ left: `${offset(installed.length) - DIVIDER + 6}px` })
              .children("Get more"),
          ),
      ),
      Hints(h, g, model.sim),
      Drawer(h, {
        key: "menu",
        props: { open: model.menu, swipeDirection: "left" },
        onEmit: {
          RequestedOpen: () => undefined,
          RequestedClose: () => CouchMessage.RequestedCloseMenu(),
          Settled: () => undefined,
          Snapped: () => undefined,
        },
        view: (drawer) =>
          h.div.class("contents").children(
            drawer.portal(h.div)?.children(
              drawer.backdrop(
                h.div.class(
                  "fixed inset-0 z-40 bg-black/50 transition-opacity duration-500 ease-out-expo data-ending-style:opacity-0 data-starting-style:opacity-0",
                ),
              ),
              drawer.viewport(h.div.class("fixed inset-y-0 left-0 z-40 flex")).children(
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
                    MENU.map((item, i) =>
                      h.button
                        .key(item)
                        .class(
                          "rounded-xl px-4 py-3 text-left text-lg font-semibold text-ink-2 transition-colors duration-200 outline-none hover:bg-white/8 hover:text-ink focus-visible:bg-white focus-visible:text-night",
                          i === 0 && "bg-white/8 text-ink",
                          i === 4 && "mt-auto",
                        )
                        .children(item),
                    ),
                  ),
              ),
            ),
          ),
      }),
      Drawer(h, {
        key: "details",
        props: { open: model.details, swipeDirection: "down" },
        onEmit: {
          RequestedOpen: () => undefined,
          RequestedClose: () => CouchMessage.RequestedCloseDetails(),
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
                      "fixed inset-0 z-40 bg-black/40 transition-opacity duration-500 ease-out-expo data-ending-style:opacity-0 data-starting-style:opacity-0",
                    ),
                  ),
                  drawer
                    .viewport(h.div.class("fixed inset-x-0 bottom-0 z-40 flex justify-center"))
                    .children(
                      drawer
                        .popup(
                          h.div.class(
                            "flex w-full max-w-4xl gap-8 rounded-t-3xl bg-panel/95 p-8 pb-12 shadow-2xl ring-1 ring-white/10 outline-none backdrop-blur-xl",
                            "transition-transform duration-500 ease-out-expo data-ending-style:translate-y-full data-starting-style:translate-y-full",
                          ),
                        )
                        .children(
                          h.div.class("w-36 shrink-0").children(TitleCard(h, g)),
                          h.div
                            .class("grid flex-1 content-start gap-3")
                            .children(
                              drawer.title(h.h2.class("m-0 text-3xl font-black tracking-tight")).children(g.title),
                              h.p.class("m-0 text-ink-2").children(`${g.maker} · ${g.year} · ${g.system}`),
                              h.p
                                .class("m-0 flex items-center gap-2 text-sm")
                                .children(
                                  LevelBar(h, g.level, "md"),
                                  h.span.class("text-ink-2").children(LEVELS[g.level].what),
                                ),
                              h.p.class("m-0 text-sm").children(Devices(h, g)),
                              h.p
                                .class("m-0 text-sm text-ink-2")
                                .children(
                                  g.state === "installed"
                                    ? `${g.size} on this computer. ${g.note ?? ""}`
                                    : `${STATES[g.state].what} ${about(g.build ?? 0)}; ${g.size} after.`,
                                ),
                            ),
                        ),
                    ),
                ),
            ),
      }),
      ConsentDialog(h, {
        game: Sim.is("Consent")(model.sim) ? byName(model.sim.name) : null,
        onYes: CouchMessage.AnsweredYes(),
        onNo: CouchMessage.AnsweredNo(),
        place: "bottom",
      }),
      Sim.is("Starting")(model.sim) &&
        h.div
          .class("fixed inset-0 z-[60] bg-black")
          .style({ viewTransitionName: "launch" })
          .children(
            h.div
              .class("absolute inset-0 opacity-50")
              .children(
                TitleCard(h, byName(model.sim.name), { wide: true, bare: true, class: "size-full rounded-none" }),
              ),
            h.p
              .class(
                "absolute bottom-10 left-1/2 m-0 -translate-x-1/2 animate-breathe text-sm font-semibold text-ink-2",
              )
              .children("Starting…"),
          ),
      playing !== null && Player(h, playing),
    );
  },
});
