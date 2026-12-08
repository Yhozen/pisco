// SPDX-License-Identifier: GPL-2.0-or-later
// Direction A, "Shelf", after RecompLauncher: a desktop library for a mouse. The last game played on top, rows of
// title cards by what a click takes, a game's page sliding in from the right, the build in the page and in Downloads.
import logo from "../../../../../docs/img/pisco.png";
import { Schema } from "effect";
import { UiSchema } from "effect/ui";
import { Html, HtmlSubscription } from "effect/ui/html";
import { Drawer, Tabs } from "effect/ui/kit";
import { about, byName, gameAt, GAMES, installed, STATES } from "../games.ts";
import type { Game, State } from "../games.ts";
import { BuildSteps, ConsentDialog, Devices, Dot, LevelBar, Player, StateChip } from "../parts.ts";
import { clock, nameOf, press, Show, Sim, simFrom, tick, yes } from "../play.ts";
import { TitleCard } from "../TitleCard.ts";

type H<M> = Html.H<M>;

const Tab = Schema.Literals(["library", "more", "downloads"]);

export const ShelfMessage = UiSchema.TaggedEnum({
  SelectedTab: { value: Schema.String },
  OpenedGame: { name: Schema.String },
  RequestedCloseGame: {},
  PressedPlay: { name: Schema.String },
  AnsweredYes: {},
  AnsweredNo: {},
  Ticked: {},
  PressedEscape: {},
});

type Msg = typeof ShelfMessage.Type;

const Play = (h: H<Msg>, g: Game, size: "lg" | "md") =>
  h.button
    .class(
      "inline-flex items-center gap-2.5 rounded-full font-semibold transition-[scale,box-shadow,background-color] duration-200 ease-spring",
      "hover:scale-[1.03] active:scale-[0.97] focus-visible:outline-2 focus-visible:outline-offset-2 focus-visible:outline-white",
      size === "lg" ? "px-7 py-3.5 text-base" : "px-5 py-2.5 text-sm",
      g.state === "installed"
        ? "bg-power text-white shadow-[0_10px_30px_-10px] shadow-power hover:bg-power-2"
        : "bg-ink text-night hover:bg-white",
    )
    .on("click", ShelfMessage.PressedPlay({ name: g.name }))
    .children(
      g.state === "installed" &&
        h.svg
          .class("size-4")
          .attrs({ viewBox: "0 0 16 16", fill: "currentColor", "aria-hidden": "true" })
          .children(h.path.attr("d", "M4 2.5v11l9.5-5.5z")),
      STATES[g.state].act,
    );

const Card = (h: H<Msg>, g: Game, sim: Sim) => {
  const building = Sim.is("Building")(sim) && sim.name === g.name ? sim.progress : null;

  return h.button
    .key(g.name)
    .class("group w-44 shrink-0 snap-start text-left outline-none")
    .attr("aria-label", `${g.title}: ${STATES[g.state].label}`)
    .on("click", ShelfMessage.OpenedGame({ name: g.name }))
    .children(
      h.div
        .class(
          "relative rounded-[10px] transition-[translate,box-shadow] duration-500 ease-out-expo",
          "group-hover:-translate-y-1.5 group-hover:shadow-[0_24px_48px_-16px_rgb(0_0_0/0.8)]",
          "group-focus-visible:-translate-y-1.5 group-focus-visible:ring-2 group-focus-visible:ring-white group-focus-visible:ring-offset-4 group-focus-visible:ring-offset-night",
        )
        .children(
          TitleCard(h, g),
          h.div
            .class("absolute top-2.5 left-2.5")
            .children(
              g.state === "installed"
                ? g.played !== undefined &&
                    h.span
                      .class("rounded-full bg-black/55 px-2.5 py-1 text-xs font-semibold backdrop-blur-md")
                      .children(g.played)
                : StateChip(h, g),
            ),
          g.state === "installed" &&
            h.span
              .class(
                "absolute right-2.5 bottom-2.5 grid size-10 place-items-center rounded-full bg-power text-white shadow-lg",
                "translate-y-2 scale-90 opacity-0 transition-all duration-300 ease-out-expo group-hover:translate-y-0 group-hover:scale-100 group-hover:opacity-100",
              )
              .children(
                h.svg
                  .class("size-4")
                  .attrs({ viewBox: "0 0 16 16", fill: "currentColor", "aria-hidden": "true" })
                  .children(h.path.attr("d", "M4 2.5v11l9.5-5.5z")),
              ),
          building !== null &&
            h.div
              .class("absolute inset-x-2.5 bottom-2.5 h-1 overflow-hidden rounded-full bg-black/50")
              .children(
                h.div
                  .class("h-full rounded-full bg-power transition-[width] duration-200")
                  .style({ width: `${building * 100}%` }),
              ),
        ),
      h.div.class("mt-3 truncate font-semibold").children(g.title),
      h.div.class("truncate text-sm text-muted").children(g.sub ?? g.maker),
      h.div.class("mt-1 flex items-center gap-1.5 text-sm text-ink-2").children(Dot(h, g.sysColor), g.system),
    );
};

const Row = (h: H<Msg>, title: string, note: string, games: ReadonlyArray<Game>, sim: Sim, delay: number) =>
  h.section
    .class("mt-12 animate-rise")
    .style({ animationDelay: `${delay}ms` })
    .children(
      h.div
        .class("mb-5 flex items-baseline gap-3 px-10")
        .children(
          h.h2.class("m-0 text-2xl font-extrabold tracking-tight").children(title),
          h.span.class("text-sm text-muted").children(note),
        ),
      h.div
        .class("no-bar flex snap-x scroll-px-10 gap-6 overflow-x-auto px-10 pt-2 pb-6")
        .children(games.map((g) => Card(h, g, sim))),
    );

const Hero = (h: H<Msg>, g: Game) =>
  h.section
    .class("relative mx-10 mt-8 h-[360px] animate-fade overflow-hidden rounded-3xl bg-night-2 ring-1 ring-white/5")
    .children(
      h.div
        .class("absolute inset-y-0 right-0 w-[68%] [mask-image:linear-gradient(to_right,transparent,black_45%)]")
        .children(
          h.div
            .class("size-full animate-[fade_1.2s_var(--ease-out-expo)_both]")
            .children(TitleCard(h, g, { wide: true, bare: true, class: "size-full rounded-none" })),
        ),
      h.div.class("absolute inset-0 bg-linear-to-t from-night-2/70 to-transparent to-50%"),
      h.div.class("relative flex h-full max-w-xl flex-col justify-center gap-4 px-12").children(
        h.p
          .class("m-0 text-xs font-semibold tracking-[0.2em] text-power uppercase")
          .children(`Continue · ${g.played ?? ""}`),
        h.h1.class("m-0 text-6xl leading-none font-black tracking-tight").children(g.title),
        h.p.class("m-0 max-w-md leading-relaxed text-ink-2").children(g.blurb),
        h.div
          .class("flex items-center gap-3 text-sm text-ink-2")
          .children(
            LevelBar(h, g.level),
            h.span("Plays through"),
            h.span.class("text-muted").children("·"),
            Dot(h, g.sysColor),
            g.system,
            h.span.class("text-muted").children("·"),
            g.size,
          ),
        h.div.class("mt-3 flex gap-3").children(
          Play(h, g, "lg"),
          h.button
            .class(
              "rounded-full px-6 py-3.5 font-semibold text-ink-2 ring-1 ring-white/15 transition-colors hover:bg-white/5 hover:text-ink",
            )
            .on("click", ShelfMessage.OpenedGame({ name: g.name }))
            .children("Its page"),
        ),
      ),
    );

const groups: ReadonlyArray<{ readonly state: State; readonly note: string }> = [
  { state: "free", note: "PISCO downloads it from its maker and builds it here" },
  { state: "steam", note: "Found in your Steam folder" },
  { state: "yours", note: "Bring the installer or the folder you have" },
];

const GamePage = (h: H<Msg>, g: Game, sim: Sim) => {
  const mine = nameOf(sim) === g.name;

  return h.div
    .class("flex h-full flex-col overflow-y-auto")
    .children(
      h.div
        .class("relative")
        .children(
          TitleCard(h, g, { wide: true, bare: true, class: "rounded-none" }),
          h.div.class("absolute inset-0 bg-linear-to-t from-panel to-transparent to-70%"),
        ),
      h.div
        .class("-mt-10 grid gap-6 px-8 pb-10")
        .children(
          h.div
            .class("relative")
            .children(
              h.h2.class("m-0 text-4xl leading-none font-black tracking-tight").children(g.title),
              g.sub !== undefined && h.p.class("mt-2 mb-0 text-ink-2").children(g.sub),
              h.p.class("mt-2 mb-0 text-sm text-muted").children(`${g.maker} · ${g.year}`),
            ),
          mine && Sim.is("Building")(sim)
            ? h.div
                .class("animate-fade rounded-2xl bg-night/60 p-5 ring-1 ring-white/5")
                .children(BuildSteps(h, g, sim.progress))
            : h.div
                .class("grid gap-3")
                .children(
                  h.div
                    .class("flex items-center gap-3")
                    .children(
                      Play(h, g, "md"),
                      g.state !== "installed" &&
                        h.span.class("text-sm text-muted").children(`${about(g.build ?? 0)}, once`),
                    ),
                  g.state !== "installed" &&
                    h.p.class("m-0 text-sm leading-relaxed text-ink-2").children(STATES[g.state].what),
                ),
          h.p.class("m-0 leading-relaxed text-ink-2").children(g.blurb),
          h.dl
            .class("m-0 grid grid-cols-[8rem_1fr] gap-x-4 gap-y-3 border-t border-white/5 pt-6 text-sm")
            .children(
              h.dt.class("text-muted").children("Checked"),
              h.dd
                .class("m-0 flex items-center gap-2")
                .children(
                  LevelBar(h, g.level, "md"),
                  { plays: "Plays through", starts: "Starts", builds: "Builds" }[g.level],
                ),
              h.dt.class("text-muted").children("Runs as"),
              h.dd.class("m-0 flex items-center gap-2").children(Dot(h, g.sysColor), g.system),
              h.dt.class("text-muted").children("Controls"),
              h.dd.class("m-0").children(Devices(h, g)),
              h.dt.class("text-muted").children("On disk"),
              h.dd.class("m-0").children(g.size),
              g.note !== undefined && [
                h.dt.class("text-muted").children("Measured"),
                h.dd.class("m-0 text-ink-2").children(g.note),
              ],
            ),
        ),
    );
};

export const Shelf = Html.component({
  name: "Shelf",
  props: Schema.Struct({
    game: Schema.UndefinedOr(Schema.String),
    show: Schema.UndefinedOr(Show),
    p: Schema.UndefinedOr(Schema.String),
  }),
  model: Schema.Struct({
    tab: Tab,
    open: Schema.NullOr(Schema.String),
    // the game the page shows, kept while it slides out
    shown: Schema.String,
    sim: Sim,
    frozen: Schema.Boolean,
  }),
  message: ShelfMessage,
}).make({
  init: ($) => ({
    tab: "library" as const,
    open: $.props.show === "detail" || $.props.show === "building" ? ($.props.game ?? null) : null,
    shown: $.props.game ?? "doom",
    sim: simFrom($.props.game, $.props.show, $.props.p),
    frozen: $.props.show === "building",
  }),
  update: {
    SelectedTab: ($, { value }) => $.evolve({ tab: value === "more" || value === "downloads" ? value : "library" }),
    OpenedGame: ($, { name }) => $.evolve({ open: name, shown: name }),
    RequestedCloseGame: ($) => $.evolve({ open: null }),
    PressedPlay: ($, { name }) => $.evolve({ sim: press(name), shown: name }),
    AnsweredYes: ($) => $.evolve({ sim: yes($.model.sim), open: nameOf($.model.sim) }),
    AnsweredNo: ($) => $.evolve({ sim: Sim.Idle() }),
    Ticked: ($) => $.evolve({ sim: tick($.model.sim) }),
    PressedEscape: ($) => $.evolve({ sim: Sim.Idle() }),
  },
  subscriptions: ({ model }) => [
    ...clock(model.sim, model.frozen, ShelfMessage.Ticked()),
    Sim.is("Running")(model.sim) &&
      HtmlSubscription.keySequences([{ key: "Escape", message: ShelfMessage.PressedEscape() }]),
  ],
  view: (h, model) => {
    const building = Sim.is("Building")(model.sim) ? byName(model.sim.name) : null;
    const lastPlayed = gameAt(installed, 0);

    return h.div.class("h-dvh overflow-y-auto bg-night pb-16").children(
      Tabs(h, {
        props: { value: model.tab, tabs: [{ value: "library" }, { value: "more" }, { value: "downloads" }] },
        onEmit: { Selected: ({ value }) => ShelfMessage.SelectedTab({ value: String(value) }) },
        view: (tabs) =>
          tabs.root(h.div).children(
            h.header
              .class(
                "sticky top-0 z-30 flex h-16 items-center gap-8 border-b border-white/5 bg-night/80 px-10 backdrop-blur-xl",
              )
              .children(
                h.a
                  .class("flex items-center gap-2.5 text-lg font-bold no-underline")
                  .attr("href", "/")
                  .children(h.img.class("size-7").attrs({ src: logo, alt: "" }), "PISCO Play"),
                tabs.list(h.nav.class("relative flex gap-1")).children(
                  (
                    [
                      ["library", "Library"],
                      ["more", "Get more"],
                      ["downloads", "Downloads"],
                    ] as const
                  ).map(([value, label]) =>
                    tabs
                      .tab({
                        element: h.button.class(
                          "relative z-10 flex items-center gap-2 rounded-lg px-4 py-2 font-semibold text-ink-2 transition-colors duration-300 outline-none hover:text-ink data-active:text-ink",
                          "focus-visible:ring-2 focus-visible:ring-white/60",
                        ),
                        value,
                      })
                      .children(
                        label,
                        value === "downloads" &&
                          building !== null &&
                          h.span
                            .class(
                              "grid size-5 animate-fade place-items-center rounded-full bg-power text-[11px] text-white",
                            )
                            .children("1"),
                      ),
                  ),
                  tabs.indicator(
                    h.span.class(
                      "absolute top-0 left-(--active-tab-left) h-(--active-tab-height) w-(--active-tab-width) rounded-lg bg-white/8",
                      "transition-[left,width] duration-500 ease-out-expo",
                    ),
                  ),
                ),
                h.span.class("flex-1"),
                h.label
                  .class(
                    "flex w-64 items-center gap-2 rounded-full bg-white/5 px-4 py-2 text-sm text-muted ring-1 ring-white/5 focus-within:ring-white/20",
                  )
                  .children(
                    h.svg
                      .class("size-4")
                      .attrs({
                        viewBox: "0 0 16 16",
                        fill: "none",
                        stroke: "currentColor",
                        "stroke-width": "1.6",
                        "aria-hidden": "true",
                      })
                      .children(h.circle.attrs({ cx: "7", cy: "7", r: "4.5" }), h.path.attr("d", "M10.5 10.5 14 14")),
                    h.input
                      .class("w-full bg-transparent text-ink outline-none placeholder:text-muted")
                      .attrs({ placeholder: "Search games", "aria-label": "Search games" }),
                  ),
                h.span
                  .class("flex items-center gap-2 text-sm text-muted")
                  .children(Dot(h, "bg-installed"), "pisco 0.3.0"),
              ),
            tabs.panel({ element: h.div, value: "library" })?.children(
              Hero(h, lastPlayed),
              Row(h, "Your games", `${installed.length} on this computer`, installed, model.sim, 80),
              groups.map((group, i) =>
                Row(
                  h,
                  STATES[group.state].label,
                  group.note,
                  GAMES.filter((g) => g.state === group.state),
                  model.sim,
                  160 + i * 80,
                ),
              ),
            ),
            tabs.panel({ element: h.div.class("animate-fade px-10 pt-10"), value: "more" })?.children(
              h.h1.class("m-0 text-4xl font-black tracking-tight").children("Get more"),
              h.p
                .class("mt-2 mb-0 text-ink-2")
                .children("Every game in the catalogue that is not on this computer yet, by what getting it takes."),
              groups.map((group) =>
                h.section
                  .class("mt-10")
                  .children(
                    h.h2
                      .class("mb-5 flex items-center gap-2 text-lg font-bold")
                      .children(Dot(h, STATES[group.state].dot), STATES[group.state].label),
                    h.div
                      .class("grid grid-cols-[repeat(auto-fill,11rem)] gap-6")
                      .children(GAMES.filter((g) => g.state === group.state).map((g) => Card(h, g, model.sim))),
                  ),
              ),
            ),
            tabs
              .panel({ element: h.div.class("animate-fade px-10 pt-10"), value: "downloads" })
              ?.children(
                h.h1.class("m-0 text-4xl font-black tracking-tight").children("Downloads"),
                building === null || !Sim.is("Building")(model.sim)
                  ? h.p
                      .class("mt-4 text-ink-2")
                      .children("Nothing is being built. A game you get shows its steps here and on its page.")
                  : h.div
                      .class("mt-8 flex max-w-3xl gap-8 rounded-2xl bg-panel p-6 ring-1 ring-white/5")
                      .children(
                        h.div.class("w-32 shrink-0").children(TitleCard(h, building)),
                        h.div
                          .class("flex-1")
                          .children(
                            h.h2.class("mt-0 mb-4 text-xl font-bold").children(building.title),
                            BuildSteps(h, building, model.sim.progress),
                          ),
                      ),
              ),
          ),
      }),
      Drawer(h, {
        props: { open: model.open !== null, swipeDirection: "right" },
        onEmit: {
          RequestedOpen: () => undefined,
          RequestedClose: () => ShelfMessage.RequestedCloseGame(),
          Settled: () => undefined,
          Snapped: () => undefined,
        },
        view: (drawer) =>
          h.div.class("contents").children(
            drawer.portal(h.div)?.children(
              drawer.backdrop(
                h.div.class(
                  "fixed inset-0 z-40 bg-black/50 backdrop-blur-[2px] transition-opacity duration-500 ease-out-expo data-ending-style:opacity-0 data-starting-style:opacity-0",
                ),
              ),
              drawer.viewport(h.div.class("fixed inset-y-0 right-0 z-40 flex")).children(
                drawer
                  .popup(
                    h.div.class(
                      "h-full w-[480px] translate-x-(--drawer-swipe-movement-x) bg-panel shadow-[-30px_0_80px_-20px_rgb(0_0_0/0.8)] ring-1 ring-white/5 outline-none",
                      "transition-transform duration-500 ease-out-expo data-ending-style:translate-x-full data-starting-style:translate-x-full",
                    ),
                  )
                  .children(
                    drawer.title(h.h2.class("sr-only")).children(byName(model.shown).title),
                    drawer
                      .close(
                        h.button
                          .class(
                            "absolute top-4 right-4 z-10 grid size-9 place-items-center rounded-full bg-black/50 text-ink backdrop-blur-md hover:bg-black/70",
                          )
                          .attr("aria-label", "Close"),
                      )
                      .children(
                        h.svg
                          .class("size-4")
                          .attrs({
                            viewBox: "0 0 16 16",
                            fill: "none",
                            stroke: "currentColor",
                            "stroke-width": "1.8",
                            "aria-hidden": "true",
                          })
                          .children(h.path.attr("d", "M4 4l8 8M12 4l-8 8")),
                      ),
                    GamePage(h, byName(model.shown), model.sim),
                  ),
              ),
            ),
          ),
      }),
      ConsentDialog(h, {
        game: Sim.is("Consent")(model.sim) ? byName(model.sim.name) : null,
        onYes: ShelfMessage.AnsweredYes(),
        onNo: ShelfMessage.AnsweredNo(),
        place: "center",
      }),
      (Sim.is("Running")(model.sim) || Sim.is("Starting")(model.sim)) &&
        (Sim.is("Running")(model.sim)
          ? Player(h, byName(model.sim.name))
          : h.div
              .class("fixed inset-0 z-[60] grid animate-fade place-items-center bg-black/90 backdrop-blur-xl")
              .children(
                h.div
                  .class("grid justify-items-center gap-5")
                  .children(
                    h.div.class("w-40 animate-breathe").children(TitleCard(h, byName(model.sim.name))),
                    h.p.class("m-0 text-sm text-ink-2").children("Starting…"),
                  ),
              )),
    );
  },
});
