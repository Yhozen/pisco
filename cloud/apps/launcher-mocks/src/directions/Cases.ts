// SPDX-License-Identifier: GPL-2.0-or-later
// Direction C, "Cases", our own: the games as cases on a shelf. The one in focus is pulled out and turned to its
// face; the rest show their spines. Ten games make a full shelf, where a grid of ten looks empty. The filter re-sorts
// the shelf and every case slides to its new place (a view transition). Arrows, Enter, Esc.
import logo from "../../../../../docs/img/pisco.png";
import { Schema } from "effect";
import { UiSchema } from "effect/ui";
import { Html, HtmlSubscription } from "effect/ui/html";
import { ListNavigation, Tabs } from "effect/ui/kit";
import { about, byName, gameAt, GAMES, installed, LEVELS, STATES, toGet } from "../games.ts";
import type { Game } from "../games.ts";
import { BuildSteps, ConsentDialog, Devices, Dot, LevelBar, Player } from "../parts.ts";
import { clock, nameOf, press, Show, Sim, simFrom, tick, yes } from "../play.ts";
import { TitleCard } from "../TitleCard.ts";

type H<M> = Html.H<M>;

const Filter = Schema.Literals(["all", "here", "more"]);

type Filter = typeof Filter.Type;

const SHELVES: Record<Filter, ReadonlyArray<Game>> = {
  all: [...installed, ...toGet],
  here: installed,
  more: toGet,
};

const shelfOf = (filter: Filter): ReadonlyArray<Game> => SHELVES[filter];

export const CasesMessage = UiSchema.TaggedEnum({
  PressedArrow: { key: Schema.String },
  PressedEnter: {},
  PressedEscape: {},
  FocusedCase: { name: Schema.String },
  SelectedFilter: { value: Schema.String },
  AnsweredYes: {},
  AnsweredNo: {},
  Ticked: {},
});

type Msg = typeof CasesMessage.Type;

const Case = (h: H<Msg>, g: Game, on: boolean, sim: Sim, launching: boolean) => {
  const building = Sim.is("Building")(sim) && sim.name === g.name ? sim.progress : null;

  return h.button
    .key(g.name)
    .class(
      "relative h-[381px] shrink-0 outline-none [perspective:1400px]",
      "transition-[width,translate] duration-[650ms] ease-out-expo",
      "[-webkit-box-reflect:below_6px_linear-gradient(transparent_78%,rgb(255_255_255/0.08))]",
      on ? "w-[254px] -translate-y-5" : "w-[46px] hover:-translate-y-2",
    )
    .style({ viewTransitionName: `case-${g.name}` })
    .attrs({
      "aria-label": `${g.title}: ${STATES[g.state].label}`,
      "aria-current": on ? "true" : undefined,
      tabindex: on ? "0" : "-1",
    })
    .on("click", on ? CasesMessage.PressedEnter() : CasesMessage.FocusedCase({ name: g.name }))
    .children(
      // the spine
      h.div
        .class(
          "absolute inset-0 overflow-hidden rounded-[4px] bg-linear-to-b from-(--a) to-(--b) text-(--ink) transition-opacity duration-300",
          on ? "opacity-0" : "opacity-100 delay-150",
        )
        .style({ "--a": g.art.a, "--b": g.art.b, "--ink": g.art.ink })
        .children(
          h.div.class("absolute inset-0 bg-linear-to-r from-white/15 via-transparent via-40% to-black/40"),
          h.span.class("absolute top-3 left-1/2 -translate-x-1/2").children(Dot(h, STATES[g.state].dot)),
          h.span
            .class(
              "absolute top-9 left-1/2 max-h-[280px] -translate-x-1/2 truncate text-[15px] font-bold tracking-tight [text-orientation:sideways] [writing-mode:vertical-rl]",
              g.art.face === "serif" && "font-serif",
              g.art.face === "mono" && "font-mono",
              g.art.face === "wide" && "text-[13px] tracking-[0.12em] uppercase",
            )
            .children(g.title),
          h.span
            .class(
              "absolute bottom-3 left-1/2 -translate-x-1/2 font-mono text-[10px] opacity-70 [writing-mode:vertical-rl]",
            )
            .children(`${g.year}`),
          building !== null &&
            h.div
              .class("absolute inset-x-0 bottom-0 bg-power/45 mix-blend-screen transition-[height] duration-200")
              .style({ height: `${building * 100}%` }),
        ),
      // the face, turned towards the person as the case comes out
      h.div
        .class(
          "absolute inset-y-0 left-0 w-[254px] origin-left transition-[opacity,rotate] duration-[650ms] ease-out-expo",
          on ? "rotate-y-0 opacity-100" : "pointer-events-none -rotate-y-75 opacity-0",
        )
        .children(
          h.div
            .class("relative shadow-[0_40px_80px_-24px_rgb(0_0_0/0.95),0_0_0_1px_rgb(255_255_255/0.08)] rounded-[10px]")
            .children(
              TitleCard(h, g, { vt: on && launching ? "launch" : undefined }),
              building !== null &&
                h.div
                  .class("absolute inset-x-3 bottom-3 h-1 overflow-hidden rounded-full bg-black/50")
                  .children(
                    h.div
                      .class("h-full rounded-full bg-power transition-[width] duration-200")
                      .style({ width: `${building * 100}%` }),
                  ),
            ),
        ),
    );
};

const Details = (h: H<Msg>, g: Game, sim: Sim) => {
  const mine = nameOf(sim) === g.name;

  return h.section
    .key(`details-${g.name}`)
    .class("mx-auto grid w-full max-w-6xl animate-rise grid-cols-[1.1fr_1fr_auto] items-start gap-12 px-12")
    .children(
      h.div(
        h.p
          .class("m-0 flex items-center gap-2 text-sm font-semibold text-ink-2")
          .children(
            Dot(h, STATES[g.state].dot),
            g.state === "installed" ? (g.played ?? "Installed") : STATES[g.state].label,
          ),
        h.h1.class("mt-2 mb-0 text-5xl leading-none font-black tracking-tight text-balance").children(g.title),
        h.p.class("mt-3 mb-0 text-ink-2").children([g.sub, `${g.maker}, ${g.year}`].filter(Boolean).join(" · ")),
      ),
      mine && Sim.is("Building")(sim)
        ? h.div.class("animate-fade").children(BuildSteps(h, g, sim.progress))
        : h.div
            .class("grid gap-3 text-sm")
            .children(
              h.p.class("m-0 text-base leading-relaxed text-ink-2").children(g.blurb),
              h.p
                .class("m-0 flex items-center gap-2")
                .children(LevelBar(h, g.level, "md"), h.span.class("text-ink-2").children(LEVELS[g.level].what)),
              h.p
                .class("m-0 flex items-center gap-2")
                .children(Dot(h, g.sysColor), g.system, h.span.class("text-muted").children("·"), Devices(h, g)),
            ),
      h.div.class("grid justify-items-end gap-2").children(
        h.button
          .class(
            "inline-flex items-center gap-2.5 rounded-full px-7 py-3.5 font-semibold transition-[scale,background-color] duration-200 ease-spring hover:scale-[1.03] active:scale-[0.97]",
            g.state === "installed"
              ? "bg-power text-white shadow-[0_10px_30px_-10px] shadow-power"
              : "bg-ink text-night",
            mine && Sim.is("Building")(sim) && "pointer-events-none opacity-40",
          )
          .on("click", CasesMessage.PressedEnter())
          .children(mine && Sim.is("Building")(sim) ? "Building…" : STATES[g.state].act),
        h.span
          .class("text-xs text-muted")
          .children(g.state === "installed" ? g.size : `${about(g.build ?? 0)}, once · ${g.size}`),
      ),
    );
};

export const Cases = Html.component({
  name: "Cases",
  props: Schema.Struct({
    game: Schema.UndefinedOr(Schema.String),
    show: Schema.UndefinedOr(Show),
    p: Schema.UndefinedOr(Schema.String),
  }),
  model: Schema.Struct({
    filter: Filter,
    focus: Schema.String,
    sim: Sim,
    launching: Schema.Boolean,
    frozen: Schema.Boolean,
  }),
  message: CasesMessage,
}).make({
  init: ($) => ({
    filter: "all" as const,
    focus: $.props.game ?? gameAt(installed, 0).name,
    sim: simFrom($.props.game, $.props.show, $.props.p),
    launching: false,
    frozen: $.props.show === "building",
  }),
  update: {
    PressedArrow: ($, { key }) => {
      const shelf = shelfOf($.model.filter);
      const at = shelf.findIndex((g) => g.name === $.model.focus);
      const next = ListNavigation.target(key, { at, last: shelf.length - 1, orientation: "horizontal", loop: "none" });

      return next === undefined || next === at ? $.model : $.evolve({ focus: gameAt(shelf, next).name });
    },
    FocusedCase: ($, { name }) => $.evolve({ focus: name }),
    PressedEnter: ($) => {
      if (Sim.is("Consent")($.model.sim)) {
        return $.evolve({ sim: yes($.model.sim) });
      }

      if (!Sim.is("Idle")($.model.sim)) {
        return $.model;
      }

      const g = byName($.model.focus);

      return g.state === "installed"
        ? $.evolve({ sim: press(g.name), launching: true }).viewTransition(["launch"])
        : $.evolve({ sim: press(g.name) });
    },
    PressedEscape: ($) => $.evolve({ sim: Sim.Idle(), launching: false }),
    SelectedFilter: ($, { value }) => {
      const filter: Filter = value === "here" || value === "more" ? value : "all";
      const shelf = shelfOf(filter);

      return $.evolve({
        filter,
        focus: shelf.some((g) => g.name === $.model.focus) ? $.model.focus : gameAt(shelf, 0).name,
      }).viewTransition(["shelf"]);
    },
    AnsweredYes: ($) => $.evolve({ sim: yes($.model.sim) }),
    AnsweredNo: ($) => $.evolve({ sim: Sim.Idle() }),
    Ticked: ($) => {
      const sim = tick($.model.sim);

      return $.evolve({ sim, launching: Sim.is("Idle")(sim) || Sim.is("Building")(sim) ? false : $.model.launching });
    },
  },
  subscriptions: ({ model }) => [
    ...clock(model.sim, model.frozen, CasesMessage.Ticked()),
    HtmlSubscription.keySequences(
      Sim.is("Running")(model.sim) || Sim.is("Starting")(model.sim)
        ? [{ key: "Escape", message: CasesMessage.PressedEscape() }]
        : Sim.is("Consent")(model.sim)
          ? [{ key: "Enter", message: CasesMessage.PressedEnter() }]
          : [
              ...["ArrowLeft", "ArrowRight", "Home", "End"].map((key) => ({
                key,
                message: CasesMessage.PressedArrow({ key }),
              })),
              { key: "Enter", message: CasesMessage.PressedEnter() },
            ],
    ),
  ],
  view: (h, model) => {
    const shelf = shelfOf(model.filter);
    const g = byName(model.focus);
    const playing = Sim.is("Running")(model.sim) ? byName(model.sim.name) : null;

    return h.div
      .class(
        "relative flex h-dvh flex-col overflow-hidden bg-night bg-[radial-gradient(ellipse_70%_55%_at_50%_0%,rgb(255_255_255/0.07),transparent)] select-none",
      )
      .children(
        // the focused game's colour, low, as light on the wall behind the shelf
        h.div
          .key(`glow-${g.name}`)
          .class(
            "pointer-events-none absolute top-[8%] left-1/2 h-[520px] w-[900px] -translate-x-1/2 animate-[fade_1.2s_var(--ease-out-expo)_both] rounded-full opacity-35 blur-[120px]",
          )
          .style({
            background: `radial-gradient(closest-side, ${g.art.a === "#f1ebdf" || g.art.a === "#d7dbe0" ? "#7a6f5c" : g.art.a}, transparent)`,
          }),
        Tabs(h, {
          props: { value: model.filter, tabs: [{ value: "all" }, { value: "here" }, { value: "more" }] },
          onEmit: { Selected: ({ value }) => CasesMessage.SelectedFilter({ value: String(value) }) },
          view: (tabs) =>
            tabs.root(h.header.class("relative z-10 flex h-20 items-center px-12")).children(
              h.a
                .class("flex items-center gap-2.5 text-lg font-bold no-underline")
                .attr("href", "/")
                .children(h.img.class("size-7").attrs({ src: logo, alt: "" }), "PISCO Play"),
              tabs.list(h.div.class("relative mx-auto flex rounded-full bg-white/5 p-1 ring-1 ring-white/5")).children(
                (
                  [
                    ["all", "All", GAMES.length],
                    ["here", "On this computer", installed.length],
                    ["more", "Get more", GAMES.length - installed.length],
                  ] as const
                ).map(([value, label, n]) =>
                  tabs
                    .tab({
                      element: h.button.class(
                        "relative z-10 rounded-full px-5 py-2 text-sm font-semibold text-muted transition-colors duration-300 outline-none hover:text-ink data-active:text-night",
                      ),
                      value,
                    })
                    .children(label, h.span.class("ml-2 font-mono text-xs opacity-60").children(`${n}`)),
                ),
                tabs.indicator(
                  h.span.class(
                    "absolute top-(--active-tab-top) left-(--active-tab-left) h-(--active-tab-height) w-(--active-tab-width) rounded-full bg-ink transition-[left,width] duration-500 ease-out-expo",
                  ),
                ),
              ),
              h.span
                .class("flex w-40 justify-end gap-2 text-sm text-muted")
                .children(Dot(h, "bg-installed"), "pisco 0.3.0"),
            ),
        }),
        h.div
          .class("relative flex flex-1 flex-col justify-center gap-14 pb-10")
          .children(
            h.div
              .class("relative mx-auto flex h-[420px] items-end gap-2.5 px-12")
              .children(shelf.map((game) => Case(h, game, game.name === model.focus, model.sim, model.launching))),
            Details(h, g, model.sim),
          ),
        h.footer
          .class("flex h-12 items-center justify-center gap-6 text-xs text-muted")
          .children(h.span("← → choose"), h.span("Enter play"), h.span("Esc leave a game")),
        ConsentDialog(h, {
          game: Sim.is("Consent")(model.sim) ? byName(model.sim.name) : null,
          onYes: CasesMessage.AnsweredYes(),
          onNo: CasesMessage.AnsweredNo(),
          place: "center",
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
