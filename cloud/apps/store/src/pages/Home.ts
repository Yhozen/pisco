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
import { LevelMark, SystemMark } from "../components/marks.ts";
import { Player } from "../player/Player.ts";
import { StoreRoute } from "../routes.ts";
import { Unreadable } from "./NotHere.ts";

const onStage = ["doom", "fastfetch", "cowsay", "neofetch", "hello32"];

const onCards = ["doom", "tag", "narbacular-drop", "fastfetch", "mohaa", "cowsay", "montezumas-revenge-2600", "desire"];

// The app whose arguments a person can write here.
const talker = "cowsay";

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
        h.div.class("hero__stage").children(
          Tabs(h, {
            key: "stage",
            props: { value: shown.app.name, tabs: playable.map(({ app }) => ({ value: app.name })) },
            onEmit: { Selected: ({ value }) => HomePageMessage.SelectedApp({ name: value }) },
            view: (tabs) =>
              tabs
                .root(h.section)
                .class("stage")
                .attr("aria-label", shown.app.title)
                .children(
                  tabs
                    .list(h.div)
                    .class("tabs__list")
                    .attr("aria-label", "Apps that run from a link")
                    .children(
                      playable.map(({ app }) =>
                        tabs
                          .tab({ element: h.button, value: app.name })
                          .key(app.name)
                          .class("tabs__tab")
                          .style({ "--dot": `var(--sys-${systemOf(app).id})` })
                          .children(app.title, " ", h.small(systemOf(app).label)),
                      ),
                    ),
                  tabs
                    .panel({ element: h.div, value: shown.app.name })
                    ?.key(shown.app.name)
                    .children(
                      shown.app.name === talker &&
                        h.label.class("cow-say").children(
                          "The cow says ",
                          h.input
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
        .class("hero")
        .attr("aria-labelledby", "home-title")
        .children(
          h.div.class("hero__copy").children(
            h.h1.attr("id", "home-title").class("t-display").children("Run anything, anywhere."),
            h.p
              .class("t-lede")
              .children(
                "Programs made for other machines, rebuilt to run in a browser tab: a console game, a Windows game of 2005, a Linux program, an Atari cartridge. Nothing to install.",
              ),
            h.ul
              .class("anywhere")
              .attrs({ role: "list", "aria-label": "Where it runs" })
              .children(
                here > 0 &&
                  h.li(
                    h.b("In this tab"),
                    h.span(`${here} ${here === 1 ? "app runs" : "apps run"} from a link. Try one here.`),
                  ),
                h.li(
                  h.b("On your computer"),
                  h.span("Install PISCO once. It builds the games you own, or that their makers give away."),
                ),
                h.li(h.b("In a terminal"), h.span(h.code("pisco run fastfetch"), " on a Mac or Linux.")),
              ),
            h.div
              .class("row")
              .children(
                h.a.class("button", "button--primary").attr("href", StoreRoute.Apps.href()).children("See every app"),
                h.a.class("button").attr("href", StoreRoute.Check.href()).children("I have a game file"),
              ),
          ),
          stage(apps),
        );
    };

    const cards = (apps: ReadonlyArray<CatalogueApp>) =>
      h.section
        .class("section")
        .attr("aria-labelledby", "home-apps")
        .children(
          h.div.class("section-head").children(
            h.h2.attr("id", "home-apps").class("t-title").children("Apps"),
            h.a
              .class("t-small")
              .attr("href", StoreRoute.Apps.href())
              .children(`All ${apps.filter((app) => !isTest(app)).length}, by system and by how far they are checked`),
          ),
          h.div.class("app-grid").children(pick(apps, onCards).map((app) => AppCard(h, app))),
        );

    const machines = (apps: ReadonlyArray<CatalogueApp>) => {
      const systems = systemsOf(apps);

      const titles = (id: string) => [...new Set(apps.flatMap((app) => (systemOf(app).id === id ? [app.title] : [])))];

      return h.section
        .class("section")
        .attr("aria-labelledby", "home-machines")
        .children(
          h.div
            .class("section-head")
            .children(
              h.h2.attr("id", "home-machines").class("t-title").children(`Anything: ${systems.length} machines so far`),
              h.span
                .class("t-small", "muted")
                .children(
                  "Each is imitated by a runtime of its own. A program’s code is compiled once, ahead of time.",
                ),
            ),
          h.ul
            .class("systems")
            .attr("role", "list")
            .children(
              systems.map((system) =>
                h.li.key(system.id).children(SystemMark(h, system), h.span(titles(system.id).join(", "))),
              ),
            ),
        );
    };

    const own = h.section
      .class("section", "own")
      .attr("aria-labelledby", "home-own")
      .children(
        h.div
          .class("stack")
          .children(
            h.h2.attr("id", "home-own").class("t-title").children("Have the game already?"),
            h.p
              .class("t-lede")
              .children(
                "Drop its installer on the page and PISCO tells you whether it knows it, and what happens next. The file is checked on your computer and never leaves it.",
              ),
            h.p(h.a.class("button", "button--primary").attr("href", StoreRoute.Check.href()).children("Check a file")),
          ),
        h.div
          .class("promise")
          .children(
            ShieldIcon(h),
            h.div(
              h.b("We never host a game."),
              " For a game we cannot give you, PISCO downloads it from its maker’s own site, or uses the copy you have, and builds it on your computer.",
            ),
          ),
      );

    const levels = h.section
      .class("section")
      .attr("aria-labelledby", "home-levels")
      .children(
        h.div
          .class("section-head")
          .children(h.h2.attr("id", "home-levels").class("t-title").children("How far each app is checked")),
        h.ul
          .class("levels")
          .attr("role", "list")
          .children(
            (["plays", "starts", "builds"] as const).map((level) =>
              h.li.key(level).children(LevelMark(h, level, "large"), h.span(LEVELS[level].what)),
            ),
            h.li(
              h.span.class("t-small", "muted").children("Not checked"),
              h.span.class("muted").children("We have not seen it run."),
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
