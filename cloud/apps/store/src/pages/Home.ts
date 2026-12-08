// SPDX-License-Identifier: GPL-2.0-or-later
// The home page, as docs/design/store/index.html draws it: an app one click away, then what else there is. The apps
// it shows are picked here by name; one the catalogue does not have is left out, and every count is the catalogue's.
import { Schema } from "effect";
import { AsyncResult } from "effect/reactivity";
import { Component, UiSchema } from "effect/ui";
import { Html } from "effect/ui/html";
import { Tabs } from "effect/ui/kit";
import type { CatalogueApp } from "../catalogue/app.ts";
import { isTest } from "../catalogue/browse.ts";
import { lastRead, ReadApps } from "../catalogue/Catalogue.ts";
import { LEVELS, systemOf, systemsOf } from "../catalogue/words.ts";
import { AppCard } from "../components/AppCard.ts";
import { ShieldIcon } from "../components/icons.ts";
import { dotOf, LevelMark, SystemMark } from "../components/marks.ts";
import { Player } from "../player/Player.ts";
import { stage as stageFrame } from "../player/stage.ts";
import { StoreRoute } from "../routes.ts";
import { button, lede, muted, row, section, sectionHead, small, stack, title } from "../ui/style.ts";
import { Unreadable } from "./NotHere.ts";

const onStage = ["doom", "fastfetch", "cowsay", "neofetch", "hello32"];

const onCards = ["doom", "tag", "narbacular-drop", "fastfetch", "mohaa", "cowsay", "montezumas-revenge-2600", "desire"];

// The app whose arguments a person can write here.
const talker = "cowsay";

// ---- Its classes ----
// Two columns on a wide window; on a narrow one, one, with the stage after the words that say what it is.
const HERO =
  "grid grid-cols-[minmax(17rem,0.78fr)_2fr] items-center gap-8 pt-8 pb-12 max-[60rem]:grid-cols-1 max-[60rem]:gap-6 max-[60rem]:pt-6";

const HERO_COPY = "grid content-center gap-6 max-[60rem]:contents";

const HERO_TITLE =
  "text-[length:clamp(2.5rem,1.2rem_+_2.9vw,3.6rem)] leading-[1.04] font-semibold tracking-[-0.025em] max-[60rem]:order-1";

const HERO_LEDE = "max-w-[38em] text-[1.125rem] leading-[1.45] tracking-[-0.005em] text-ink-2 max-[60rem]:order-2";

const ANYWHERE = "grid border-t border-rule text-sm/[1.55] tracking-normal max-[60rem]:order-4";

const ANYWHERE_ITEM =
  "grid grid-cols-[8.5rem_1fr] gap-3 border-b border-rule py-[0.6rem] max-[36rem]:grid-cols-1 max-[36rem]:gap-[0.1rem]";

const TABS = "flex gap-1 overflow-x-auto border-b border-white/8 bg-[#0c0c0b] p-2 [scrollbar-width:none]";

const TAB =
  "grid flex-none cursor-pointer gap-[0.15rem] rounded-sm border-0 bg-transparent px-[0.8rem] py-2 text-left text-sm/[1.2] font-medium tracking-normal text-stage-muted transition-[background-color,color] duration-(--t-fast) hover:text-white data-active:bg-white/9 data-active:text-white";

const TAB_SYSTEM =
  "inline-flex items-center gap-[0.4em] text-xs/none font-normal tracking-normal before:size-[0.45em] before:rounded-full before:bg-(--dot)";

const COW_SAY =
  "flex items-center gap-2 border-b border-white/8 px-3 py-2 text-xs/[1.55] tracking-normal text-stage-muted";

const COW_WORDS =
  "h-8 max-w-[22rem] flex-1 rounded-sm border border-white/16 bg-white/5 px-[0.6rem] font-mono text-sm leading-none text-white";

const APP_GRID = "grid grid-cols-[repeat(auto-fill,minmax(min(100%,15.5rem),1fr))] gap-x-6 gap-y-8";

const SYSTEMS = "columns-[2_22rem] gap-x-12";

const SYSTEM =
  "grid break-inside-avoid grid-cols-[11rem_1fr] gap-3 border-t border-rule py-[0.7rem] text-sm/[1.55] tracking-normal max-[36rem]:grid-cols-1 max-[36rem]:gap-[0.2rem]";

const OWN = "grid grid-cols-[1fr_1fr] items-center gap-8 max-[60rem]:grid-cols-1";

const PROMISE =
  "grid grid-cols-[auto_1fr] items-start gap-3 rounded-md border border-rule bg-surface p-4 text-sm/[1.55] tracking-normal [&_svg]:mt-[0.1rem] [&_svg]:size-5 [&_svg]:text-level-plays";

const LEVELS_LIST = "grid max-w-[52rem] border-t border-rule";

const LEVEL =
  "grid grid-cols-[7rem_1fr] items-baseline gap-4 border-b border-rule py-[0.8rem] text-sm/[1.55] tracking-normal max-[36rem]:grid-cols-1 max-[36rem]:gap-[0.3rem]";

const pick = (apps: ReadonlyArray<CatalogueApp>, names: ReadonlyArray<string>) =>
  names.flatMap((name) => apps.filter((app) => app.name === name));

export const HomePageMessage = UiSchema.TaggedEnum({
  SelectedApp: { name: Schema.String },
  UpdatedWords: { text: Schema.String },
});

export const HomePageNoDeps = Html.component({
  name: "HomePage",
  model: Schema.Struct({ selected: Schema.NullOr(Schema.String), words: Schema.String }),
  message: HomePageMessage,
  queries: { apps: { query: ReadApps, args: () => ({}) } },
}).make({
  init: () => ({ selected: null, words: "Hello from PISCO" }),
  update: {
    SelectedApp: ($, { name }) => $.evolve({ selected: name }),
    UpdatedWords: ($, { text }) => $.evolve({ words: text }),
  },
  view: (h, { selected, words }) => {
    const stage = (apps: ReadonlyArray<CatalogueApp>) => {
      const playable = pick(apps, onStage).flatMap((app) => (app.play === null ? [] : [{ app, play: app.play }]));
      const shown = playable.find(({ app }) => app.name === selected) ?? playable[0];

      return (
        shown !== undefined &&
        h.div.class("min-w-0 max-[60rem]:order-3").children(
          Tabs(h, {
            key: "stage",
            props: { value: shown.app.name, tabs: playable.map(({ app }) => ({ value: app.name })) },
            onEmit: { Selected: ({ value }) => HomePageMessage.SelectedApp({ name: value }) },
            view: (tabs) =>
              tabs
                .root(h.section)
                .class(stageFrame)
                .attr("aria-label", shown.app.title)
                .children(
                  tabs
                    .list(h.div)
                    .class(TABS)
                    .attr("aria-label", "Apps that run from a link")
                    .children(
                      playable.map(({ app }) =>
                        tabs
                          .tab({ element: h.button, value: app.name })
                          .key(app.name)
                          .class(TAB, dotOf(systemOf(app).id))
                          .children(app.title, " ", h.small.class(TAB_SYSTEM).children(systemOf(app).label)),
                      ),
                    ),
                  tabs
                    .panel({ element: h.div, value: shown.app.name })
                    ?.key(shown.app.name)
                    .children(
                      shown.app.name === talker &&
                        h.label.class(COW_SAY).children(
                          "The cow says ",
                          h.input
                            .class(COW_WORDS)
                            .attrs({ maxlength: "60", autocomplete: "off" })
                            .value(words)
                            .on("input", ({ value }) => HomePageMessage.UpdatedWords({ text: value })),
                        ),
                      Player(h, {
                        key: shown.app.name,
                        props: {
                          app: shown.app,
                          play: shown.play,
                          args: shown.app.name === talker ? words : undefined,
                        },
                      }),
                    ),
                ),
          }),
        )
      );
    };

    const hero = (apps: ReadonlyArray<CatalogueApp>) => {
      const here = apps.filter((app) => app.play !== null && !isTest(app)).length;

      return h.section
        .class(HERO)
        .attr("aria-labelledby", "home-title")
        .children(
          h.div.class(HERO_COPY).children(
            h.h1.attr("id", "home-title").class(HERO_TITLE).children("Run anything, anywhere."),
            h.p
              .class(HERO_LEDE)
              .children(
                "Programs made for other machines, rebuilt to run in a browser tab: a console game, a Windows game of 2005, a Linux program, an Atari cartridge. Nothing to install.",
              ),
            h.ul
              .class(ANYWHERE)
              .attrs({ role: "list", "aria-label": "Where it runs" })
              .children(
                here > 0 &&
                  h.li
                    .class(ANYWHERE_ITEM)
                    .children(
                      h.b.class("font-semibold").children("In this tab"),
                      h.span(`${here} ${here === 1 ? "app runs" : "apps run"} from a link. Try one here.`),
                    ),
                h.li
                  .class(ANYWHERE_ITEM)
                  .children(
                    h.b.class("font-semibold").children("On your computer"),
                    h.span("Install PISCO once. It builds the games you own, or that their makers give away."),
                  ),
                h.li
                  .class(ANYWHERE_ITEM)
                  .children(
                    h.b.class("font-semibold").children("In a terminal"),
                    h.span(
                      h.code.class("font-mono text-xs/[1.5] tracking-normal").children("pisco run fastfetch"),
                      " on a Mac or Linux.",
                    ),
                  ),
              ),
            h.div
              .class(row, "max-[60rem]:order-5")
              .children(
                h.a.class(button("primary")).attr("href", StoreRoute.Apps.href()).children("See every app"),
                h.a.class(button()).attr("href", StoreRoute.Check.href()).children("I have a game file"),
              ),
          ),
          stage(apps),
        );
    };

    const cards = (apps: ReadonlyArray<CatalogueApp>) =>
      h.section
        .class(section)
        .attr("aria-labelledby", "home-apps")
        .children(
          h.div.class(sectionHead).children(
            h.h2.attr("id", "home-apps").class(title).children("Apps"),
            h.a
              .class(small)
              .attr("href", StoreRoute.Apps.href())
              .children(`All ${apps.filter((app) => !isTest(app)).length}, by system and by how far they are checked`),
          ),
          h.div.class(APP_GRID).children(pick(apps, onCards).map((app) => AppCard(h, app))),
        );

    const machines = (apps: ReadonlyArray<CatalogueApp>) => {
      const systems = systemsOf(apps);

      const titles = (id: string) => [...new Set(apps.flatMap((app) => (systemOf(app).id === id ? [app.title] : [])))];

      return h.section
        .class(section)
        .attr("aria-labelledby", "home-machines")
        .children(
          h.div
            .class(sectionHead)
            .children(
              h.h2.attr("id", "home-machines").class(title).children(`Anything: ${systems.length} machines so far`),
              h.span
                .class(small, muted)
                .children(
                  "Each is imitated by a runtime of its own. A program’s code is compiled once, ahead of time.",
                ),
            ),
          h.ul
            .class(SYSTEMS)
            .attr("role", "list")
            .children(
              systems.map((system) =>
                h.li
                  .key(system.id)
                  .class(SYSTEM)
                  .children(SystemMark(h, system), h.span.class("text-ink-2").children(titles(system.id).join(", "))),
              ),
            ),
        );
    };

    const own = h.section
      .class(section, OWN)
      .attr("aria-labelledby", "home-own")
      .children(
        h.div
          .class(stack, "gap-4")
          .children(
            h.h2.attr("id", "home-own").class(title).children("Have the game already?"),
            h.p
              .class(lede)
              .children(
                "Drop its installer on the page and PISCO tells you whether it knows it, and what happens next. The file is checked on your computer and never leaves it.",
              ),
            h.p(h.a.class(button("primary")).attr("href", StoreRoute.Check.href()).children("Check a file")),
          ),
        h.div
          .class(PROMISE)
          .children(
            ShieldIcon(h),
            h.div(
              h.b("We never host a game."),
              " For a game we cannot give you, PISCO downloads it from its maker’s own site, or uses the copy you have, and builds it on your computer.",
            ),
          ),
      );

    const levels = h.section
      .class(section)
      .attr("aria-labelledby", "home-levels")
      .children(
        h.div
          .class(sectionHead)
          .children(h.h2.attr("id", "home-levels").class(title).children("How far each app is checked")),
        h.ul
          .class(LEVELS_LIST)
          .attr("role", "list")
          .children(
            (["plays", "starts", "builds"] as const).map((level) =>
              h.li
                .key(level)
                .class(LEVEL)
                .children(LevelMark(h, level, "large"), h.span(LEVELS[level].what)),
            ),
            h.li
              .class(LEVEL)
              .children(
                h.span.class(small, muted).children("Not checked"),
                h.span.class(muted).children("We have not seen it run."),
              ),
          ),
      );

    return AsyncResult.match(lastRead(h.queries.apps), {
      onInitial: () => h.div(hero([]), own, levels),
      onFailure: () => h.div(hero([]), Unreadable(h), own, levels),
      onSuccess: ({ value }) => h.div(hero(value), cards(value), machines(value), own, levels),
    });
  },
});

export const HomePage = HomePageNoDeps.pipe(Component.provide(ReadApps.layer));
